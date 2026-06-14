import time
import binascii
import argparse
import util
import itertools
import os
import platform
import ctypes
import re

advisory = """
NOTE: Firmware might behave slightly differently when using loadfw than when flashed from SD card.
Please remember to test flashing your firmware version via SD card before opening a pull request.
"""


class CoreMIDISysexSender:
    """Send complete SysEx messages through CoreMIDI's dedicated SysEx API."""

    def __init__(self, port, target_name=None, verbose=False):
        import ctypes.util

        coremidi_path = ctypes.util.find_library("CoreMIDI")
        if coremidi_path is None:
            raise RuntimeError("Could not find CoreMIDI framework")

        corefoundation_path = ctypes.util.find_library("CoreFoundation")
        if corefoundation_path is None:
            raise RuntimeError("Could not find CoreFoundation framework")

        self.ctypes = ctypes
        self.coremidi = ctypes.cdll.LoadLibrary(coremidi_path)
        self.corefoundation = ctypes.cdll.LoadLibrary(corefoundation_path)
        self.verbose = verbose

        self.coremidi.MIDIGetNumberOfDestinations.restype = ctypes.c_ulong
        self.coremidi.MIDIGetDestination.argtypes = [ctypes.c_ulong]
        self.coremidi.MIDIGetDestination.restype = ctypes.c_uint32
        self.coremidi.MIDIObjectGetStringProperty.argtypes = [
            ctypes.c_uint32,
            ctypes.c_void_p,
            ctypes.POINTER(ctypes.c_void_p),
        ]
        self.coremidi.MIDIObjectGetStringProperty.restype = ctypes.c_int32
        self.coremidi.MIDISendSysex.argtypes = [
            ctypes.POINTER(self.MIDISysexSendRequest)
        ]
        self.coremidi.MIDISendSysex.restype = ctypes.c_int32
        self.corefoundation.CFStringGetCString.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.c_long,
            ctypes.c_uint32,
        ]
        self.corefoundation.CFStringGetCString.restype = ctypes.c_bool
        self.corefoundation.CFRelease.argtypes = [ctypes.c_void_p]
        self.corefoundation.CFRelease.restype = None

        destination_count = self.coremidi.MIDIGetNumberOfDestinations()
        destinations = []
        for index in range(destination_count):
            destination = self.coremidi.MIDIGetDestination(index)
            if destination == 0:
                continue
            name = self._get_destination_name(destination)
            destinations.append((index, destination, name))

        if self.verbose:
            util.note(
                f"# loadfw: requested MIDI target {target_name!r}; "
                f"CoreMIDI exposes {len(destinations)} destinations"
            )
            for index, _, name in destinations:
                util.note(
                    f"# loadfw: CoreMIDI destination {index}: {name or '<unnamed>'}"
                )

        chosen = choose_coremidi_destination(destinations, target_name)
        if chosen is None and port < len(destinations):
            chosen = destinations[port]
            if self.verbose:
                util.note(
                    f"# loadfw: CoreMIDI destination name match failed for {target_name!r}; "
                    f"falling back to destination index {port}"
                )

        if chosen is None:
            raise RuntimeError(
                f"CoreMIDI destination matching {target_name!r} was not available"
            )

        self.destination_index, self.destination, self.destination_name = chosen
        if self.verbose:
            util.note(
                f"# loadfw: using CoreMIDI destination {self.destination_index}: "
                f"{self.destination_name or '<unnamed>'}"
            )

    class MIDISysexSendRequest(ctypes.Structure):
        pass

    MIDISysexSendRequest._fields_ = [
        ("destination", ctypes.c_uint32),
        ("data", ctypes.POINTER(ctypes.c_ubyte)),
        ("bytesToSend", ctypes.c_uint32),
        ("complete", ctypes.c_bool),
        ("reserved", ctypes.c_ubyte * 3),
        ("completionProc", ctypes.c_void_p),
        ("completionRefCon", ctypes.c_void_p),
    ]

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        return False

    def _resolve_property(self, object_ref, property_name):
        try:
            property_id = ctypes.c_void_p.in_dll(self.coremidi, property_name)
        except ValueError:
            return None

        property_value = ctypes.c_void_p()
        status = self.coremidi.MIDIObjectGetStringProperty(
            object_ref, property_id, ctypes.byref(property_value)
        )
        if status != 0 or not property_value.value:
            return None

        try:
            buffer = ctypes.create_string_buffer(512)
            if self.corefoundation.CFStringGetCString(
                property_value,
                buffer,
                len(buffer),
                0x08000100,  # kCFStringEncodingUTF8
            ):
                return buffer.value.decode("utf-8", errors="replace")
            return None
        finally:
            self.corefoundation.CFRelease(property_value)

    def _get_destination_name(self, destination):
        for property_name in ("kMIDIPropertyDisplayName", "kMIDIPropertyName"):
            name = self._resolve_property(destination, property_name)
            if name:
                return name
        return None

    def send_message(self, msg):
        if not msg or msg[0] != 0xF0 or msg[-1] != 0xF7:
            raise RuntimeError(
                "CoreMIDI SysEx sender can only send complete SysEx messages"
            )

        data = bytes(msg)
        data_buffer = (self.ctypes.c_ubyte * len(data)).from_buffer_copy(data)
        request = self.MIDISysexSendRequest(
            self.destination,
            self.ctypes.cast(data_buffer, self.ctypes.POINTER(self.ctypes.c_ubyte)),
            len(data),
            False,
            (self.ctypes.c_ubyte * 3)(0, 0, 0),
            None,
            None,
        )

        status = self.coremidi.MIDISendSysex(self.ctypes.byref(request))
        if status != 0:
            raise RuntimeError(f"CoreMIDI MIDISendSysex failed with OSStatus {status}")

        # MIDISendSysex is asynchronous and mutates the request until completion.
        deadline = time.monotonic() + 30
        while not request.complete:
            if time.monotonic() >= deadline:
                request.complete = True
                raise TimeoutError(
                    "Timed out waiting for CoreMIDI SysEx send to complete"
                )
            time.sleep(0.005)


def normalize_midi_name(name):
    if name is None:
        return ""
    return " ".join(str(name).casefold().split())


def extract_midi_port_number(name):
    matches = re.findall(r"\b(\d+)\b", normalize_midi_name(name))
    if not matches:
        return None
    return int(matches[-1])


def score_midi_port_name(candidate_name, target_name):
    candidate = normalize_midi_name(candidate_name)
    target = normalize_midi_name(target_name)
    if not candidate or not target:
        return 0

    if candidate == target:
        return 100

    score = 0
    if "deluge" in candidate and "deluge" in target:
        score += 10

    if candidate in target or target in candidate:
        score += 25

    candidate_port = extract_midi_port_number(candidate)
    target_port = extract_midi_port_number(target)
    if candidate_port is not None and candidate_port == target_port:
        score += 20

    candidate_tokens = set(candidate.split())
    target_tokens = set(target.split())
    score += len(candidate_tokens & target_tokens)
    return score


def choose_coremidi_destination(destinations, target_name):
    if not destinations:
        return None
    if target_name is None:
        return destinations[0]

    best_destination = None
    best_score = 0
    for destination in destinations:
        candidate_name = destination[2]
        score = score_midi_port_name(candidate_name, target_name)
        if score > best_score:
            best_destination = destination
            best_score = score

    return best_destination if best_score > 0 else None


def use_coremidi_sysex_sender():
    return platform.system() == "Darwin"


def argparser():
    parser = argparse.ArgumentParser(
        prog="loadfw",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        description="Send firmware to Deluge via MIDI",
        epilog="""\nusage example: dbt loadfw relwithdebinfo
                  Send build/relwithdebinfo/deluge.bin to MIDI port identified with deluge,
                  using hex key stored in .deluge_hex_key.""",
        exit_on_error=False,
    )
    parser.group = "Development"
    parser.add_argument(
        "build",
        help="""Path to firmware binary file, or build type.
                Examples:
                   ./build/Debug/deluge.bin # Sends the specified file
                   release                  # Sends ./build/release/deluge.bin""",
    )
    parser.add_argument(
        "-p",
        "--port",
        type=int,
        help="""MIDI output port. Default is first port with device called Deluge.
                Use dbt loadfw -h to list available ports.""",
    )
    parser.add_argument(
        "-k",
        "--key",
        help="""Deluge hex key. 8 digit key in SETTINGS > COMMUNITY FEATURES
                > ALLOW INSECURE DEVELOP SYSEX MESSAGES. Defaults to string
                stored in .deluge_hex_key, or an interactive request for the key.""",
    )
    parser.add_argument(
        "-d",
        "--delay",
        default=2,
        type=int,
        help="""Delay in ms between SysEx packets. Default is 2.
                Increase in case of checksum errors.""",
    )
    parser.add_argument(
        "-o",
        "--outfile",
        help="Output SysEx data to file specified, instead of sending it over MIDI.",
    )
    parser.add_argument(
        "-v",
        "--verbose",
        action="store_true",
        help="Print detailed MIDI port selection and SysEx send diagnostics.",
    )

    return parser


def pack_8_to_7_bits(src, dstsize):
    packets = (len(src) + 6) // 7
    dst = bytearray(dstsize)
    for i in range(packets):
        ipos = 7 * i
        opos = 8 * i
        for j in range(7):
            if ipos + j < len(src):
                temp = src[ipos + j] & 0x7F
                dst[opos + 1 + j] = temp
                if src[ipos + j] & 0x80:
                    dst[opos] |= 1 << j
    return dst


def deluge_sysex_message_firmware_segment(segment_number, segment_data, handshake):
    data = bytearray(601)

    data[0] = 0xF0  # Sysex Start

    data[1] = 0x00  # Deluge SysEx ID
    data[2] = 0x21  # Deluge SysEx ID
    data[3] = 0x7B  # Deluge SysEx ID
    data[4] = 0x01  # Deluge SysEx ID

    data[5] = 3  # Deluge Debug
    data[6] = 1  # Deluge Send Firmware

    data[7:12] = pack_8_to_7_bits(handshake.to_bytes(4, byteorder="little"), 5)

    data[12] = segment_number & 0x7F  # Position Lower 7 bits
    data[13] = (segment_number >> 7) & 0x7F  # Position Upper 7 bits

    data[14:-1] = pack_8_to_7_bits(segment_data, 586)  # Packed Data

    data[-1] = 0xF7  # Sysex End

    return data


def deluge_sysex_message_firmware_load(checksum, length, handshake):
    data = bytearray(22)

    data[0] = 0xF0  # Sysex Start

    data[1] = 0x00  # Deluge SysEx ID
    data[2] = 0x21  # Deluge SysEx ID
    data[3] = 0x7B  # Deluge SysEx ID
    data[4] = 0x01  # Deluge SysEx ID

    data[5] = 3  # Deluge Debug
    data[6] = 2  # Deluge Load Firmware

    data[7:21] = pack_8_to_7_bits(
        handshake.to_bytes(4, byteorder="little")
        + length.to_bytes(4, byteorder="little")
        + checksum.to_bytes(4, byteorder="little"),
        14,
    )

    data[21] = 0xF7  # Sysex End

    return data


def make_sysex_messages(binary, handshake):
    checksum = binascii.crc32(binary)
    length = len(binary)
    messages = []
    for i, segment in enumerate(itertools.batched(binary, 512)):
        messages.append(deluge_sysex_message_firmware_segment(i, segment, handshake))
    messages.append(deluge_sysex_message_firmware_load(checksum, length, handshake))
    return messages


def load_fw(output, handshake, file, delay_ms=2, output_to_file=False, verbose=False):
    with open(file, "rb") as f:
        binary = f.read()

    sysex_data = make_sysex_messages(binary, handshake)

    print(advisory)

    if output_to_file:
        with open(output, "wb") as f:
            text = f"Writing SysEx File '{f.name}': "
            for msg in util.progressbar(sysex_data, text):
                f.write(msg)

    else:
        with output:
            for index, msg in enumerate(
                util.progressbar(sysex_data, "Firmware Upload: "), start=1
            ):
                if verbose:
                    util.note(
                        f"# loadfw: sending packet {index}/{len(sysex_data)} "
                        f"({len(msg)} bytes)"
                    )
                output.send_message(msg)
                time.sleep(0.001 * delay_ms)


def try_read_hex_key():
    name = ".deluge_hex_key"
    try:
        with open(name, "r") as f:
            return f.read().strip()
    except FileNotFoundError:
        hex_key = input(
            "Enter hex key from COMMUNITY FEATURES > ALLOW INSECURE DEVELOP SYSEX MESSAGES: "
        )
        if "Y" == input("Save hex key (Y/N)? ").upper():
            with open(name, "w") as f:
                f.write(hex_key)
        return hex_key


def find_binary(build):
    if os.path.isfile(build):
        return build
    id = build.upper()
    if id == "RELEASE":
        return "build/Release/deluge.bin"
    if id == "DEBUG":
        return "build/Debug/deluge.bin"
    if id == "RELWITHDEBINFO":
        return "build/RelWithDebInfo/deluge.bin"
    raise RuntimeError(
        f"""Unknown build type: {build}. Should be either
                           path to a binary, or one of: release, debug, or
                           relwithdebinfo."""
    )


def main():
    try:
        import rtmidi
    except ImportError:
        util.install_rtmidi()
    finally:
        import rtmidi

    hex_key = None
    binary = None
    delay = None
    output = None
    output_to_file = True
    parser = argparser()
    ok = False
    try:
        args = parser.parse_args()
        binary = find_binary(args.build)
        hex_key = args.key or try_read_hex_key()
        output = args.outfile
        if output is None:
            output_to_file = False
            midiout = rtmidi.MidiOut()
            port = util.ensure_midi_port("output", midiout, args.port)
            if use_coremidi_sysex_sender():
                target_name = midiout.get_port_name(port)
                output = CoreMIDISysexSender(
                    port, target_name=target_name, verbose=args.verbose
                )
            else:
                output = midiout
                output.open_port(port)
                if args.verbose:
                    util.note(
                        f"# loadfw: opened MIDI output port {port}: "
                        f"{midiout.get_port_name(port)}"
                    )
        delay = args.delay
        ok = True
    except Exception as e:
        util.note(f"ERROR: {e}")
    finally:
        if not ok:
            util.report_available_midi_ports("output", rtmidi.MidiOut())
            exit(1)

    load_fw(output, int(hex_key, 16), binary, delay, output_to_file, args.verbose)


if __name__ == "__main__":
    main()

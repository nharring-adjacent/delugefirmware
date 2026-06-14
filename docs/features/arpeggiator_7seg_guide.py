#!/usr/bin/env python3
"""Generate a 7Seg-focused arpeggiator explanation PDF."""

from __future__ import annotations

import os
import textwrap
from pathlib import Path

os.environ.setdefault("MPLCONFIGDIR", "/private/tmp/mpl")

import matplotlib.pyplot as plt
from matplotlib.backends.backend_pdf import PdfPages
from matplotlib.patches import FancyBboxPatch, Rectangle


OUT = Path(__file__).with_name("arpeggiator_7seg_guide.pdf")

BG = "#f7f5ef"
INK = "#222222"
MUTED = "#5f5a50"
GRID = "#d8d1c3"
ACCENT = "#2f6f73"
ACCENT2 = "#b35b2d"
ACCENT3 = "#6b5aa7"
REST = "#e6e0d5"
MONO = "DejaVu Sans Mono"
SANS = "DejaVu Sans"


def wrap(text: str, width: int = 84) -> str:
    return "\n".join(textwrap.wrap(text, width=width))


def page(pdf: PdfPages, title: str):
    fig = plt.figure(figsize=(11, 8.5), facecolor=BG)
    ax = fig.add_axes([0, 0, 1, 1])
    ax.set_axis_off()
    ax.set_xlim(0, 1)
    ax.set_ylim(0, 1)
    ax.text(0.055, 0.945, title, fontsize=22, fontweight="bold", color=INK, family=SANS)
    ax.text(
        0.945,
        0.04,
        "7Seg labels verified from src/deluge/gui/l10n/seven_segment.json",
        ha="right",
        fontsize=8,
        color=MUTED,
        family=SANS,
    )
    return fig, ax


def chip(ax, x, y, text, fc="#fffdfa", ec=GRID, fs=10, w=None):
    w = w or 0.022 + 0.011 * len(text)
    h = 0.035
    patch = FancyBboxPatch(
        (x, y - h / 2),
        w,
        h,
        boxstyle="round,pad=0.006,rounding_size=0.006",
        linewidth=1,
        edgecolor=ec,
        facecolor=fc,
    )
    ax.add_patch(patch)
    ax.text(
        x + w / 2,
        y,
        text,
        ha="center",
        va="center",
        fontsize=fs,
        family=MONO,
        color=INK,
    )
    return w


def paragraph(ax, x, y, text, width=86, fs=10.5, leading=0.027, color=INK):
    lines = wrap(text, width).splitlines()
    for i, line in enumerate(lines):
        ax.text(
            x, y - i * leading, line, fontsize=fs, color=color, family=SANS, va="top"
        )
    return y - len(lines) * leading


def step_grid(ax, x, y, title, notes, colors=None, cell_w=0.052, cell_h=0.052, fs=10):
    ax.text(x, y + 0.035, title, fontsize=11, fontweight="bold", family=SANS, color=INK)
    colors = colors or {}
    for i, note in enumerate(notes):
        fc = REST if note == "-" else colors.get(note.rstrip("+"), "#fffdfa")
        ec = GRID if note == "-" else "#615b51"
        rect = Rectangle(
            (x + i * cell_w, y - cell_h),
            cell_w * 0.94,
            cell_h,
            facecolor=fc,
            edgecolor=ec,
            linewidth=1,
        )
        ax.add_patch(rect)
        ax.text(
            x + i * cell_w + cell_w * 0.47,
            y - cell_h / 2,
            note,
            ha="center",
            va="center",
            fontsize=fs,
            family=MONO,
            color=INK if note != "-" else MUTED,
        )
        ax.text(
            x + i * cell_w + cell_w * 0.47,
            y - cell_h - 0.018,
            str(i + 1),
            ha="center",
            fontsize=7,
            color=MUTED,
        )


def chord_stack(ax, x, y, title, notes, colors):
    ax.text(x, y + 0.035, title, fontsize=11, fontweight="bold", family=SANS, color=INK)
    for i, note in enumerate(notes):
        rect = Rectangle(
            (x, y - i * 0.047),
            0.09,
            0.038,
            facecolor=colors[note],
            edgecolor="#615b51",
            linewidth=1,
        )
        ax.add_patch(rect)
        ax.text(
            x + 0.045,
            y - i * 0.047 + 0.019,
            note,
            ha="center",
            va="center",
            fontsize=11,
            family=MONO,
        )


def setting_table(ax, x, y, rows, col_widths=(0.16, 0.28, 0.38), row_h=0.053):
    for r, row in enumerate(rows):
        yy = y - r * row_h
        for c, text in enumerate(row):
            xx = x + sum(col_widths[:c])
            rect = Rectangle(
                (xx, yy - row_h),
                col_widths[c],
                row_h,
                facecolor="#fffdfa",
                edgecolor=GRID,
                linewidth=1,
            )
            ax.add_patch(rect)
            family = MONO if c < 2 else SANS
            fs = 10 if c < 2 else 9
            ax.text(
                xx + 0.012,
                yy - row_h / 2,
                text,
                va="center",
                fontsize=fs,
                family=family,
                color=INK,
            )


def main() -> None:
    colors = {
        "C": "#f1c66b",
        "E": "#80bd9e",
        "G": "#7aa7c7",
        "B": "#c08497",
        "D": "#b7a6d8",
    }

    with PdfPages(OUT) as pdf:
        fig, ax = page(pdf, "Deluge ARP on 7Seg: settings that interact")
        y = paragraph(
            ax,
            0.06,
            0.885,
            "Read the ARP as three layers. First choose a shortcut or use CUST. Then OMOD decides how octaves move, "
            "NMOD decides how held notes are indexed, and OCTA decides how many octave lanes exist. Timing controls "
            "such as RHYT, LENG, and REPE sit on top of that pitch engine.",
            95,
            11,
        )
        ax.text(
            0.06,
            y - 0.02,
            "Shortcut mapping",
            fontsize=14,
            fontweight="bold",
            family=SANS,
        )
        rows = [
            ("display", "sets", "use when"),
            ("OFF", "ARP off", "The held notes pass through normally."),
            ("UP", "OMOD UP, NMOD UP", "Low to high, then next octave."),
            ("DOWN", "OMOD DOWN, NMOD DOWN", "High to low, then lower octave."),
            ("BOTH", "OMOD ALT, NMOD UP", "Classic up then back down across octaves."),
            (
                "RAND",
                "OMOD RAND, NMOD RAND",
                "Each sounding step chooses note and octave.",
            ),
            (
                "WALK",
                "OMOD ALT, NMOD WLK2",
                "A biased random walk through the held notes.",
            ),
            (
                "CUST",
                "edit OMOD and NMOD",
                "The useful mode for deliberate interactions.",
            ),
        ]
        setting_table(ax, 0.06, y - 0.065, rows, (0.13, 0.28, 0.45), 0.047)
        ax.text(
            0.06,
            0.24,
            "Core labels used below",
            fontsize=14,
            fontweight="bold",
            family=SANS,
        )
        x = 0.06
        label_y = 0.19
        for label in [
            "OCTA",
            "OMOD",
            "NMOD",
            "RHYT",
            "LENG",
            "REPE",
            "CHRD",
            "CPRO",
            "BASS",
            "SWAP",
            "RATC",
            "RPRO",
            "LOCK",
        ]:
            w = 0.022 + 0.011 * len(label)
            if x + w > 0.93:
                x = 0.06
                label_y -= 0.048
            x += chip(ax, x, label_y, label, fc="#fffdfa", w=w) + 0.012
        paragraph(
            ax,
            0.06,
            0.095,
            "The note examples use common chord forms only to show the result: C-E-G, C-E-G-B, and C-E-G-B-D. "
            "Transpose the same shapes to any root.",
            96,
            10,
            color=MUTED,
        )
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "NMOD with one octave")
        paragraph(
            ax,
            0.06,
            0.885,
            "With OCTA set to 1, OMOD has no room to move. That makes these examples the cleanest way to hear NMOD. "
            "The held notes are sorted low-to-high unless the display says PLAY or PATT.",
            96,
            11,
        )
        step_grid(
            ax,
            0.06,
            0.73,
            "3 notes: C-E-G, NMOD UP",
            ["C", "E", "G", "C", "E", "G"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.58,
            "3 notes: C-E-G, NMOD DOWN",
            ["G", "E", "C", "G", "E", "C"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.43,
            "3 notes: C-E-G, NMOD UPDN",
            ["C", "E", "G", "G", "E", "C", "C", "E"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.28,
            "3 notes: C-E-G, NMOD PEND",
            ["C", "E", "G", "E", "C", "E", "G", "E"],
            colors,
        )
        paragraph(
            ax,
            0.58,
            0.73,
            "UPDN repeats the turn notes. PEND does not. That is the practical difference when a line feels like it is "
            "hesitating at the top or bottom.",
            44,
            10.5,
        )
        paragraph(
            ax,
            0.58,
            0.51,
            "PLAY keeps input order. If you press G, then C, then E, PLAY follows G-C-E. PATT stores a generated order "
            "for the held-note set and can be reselected for a fresh order.",
            44,
            10.5,
        )
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "NMOD with 4 and 5 note forms")
        paragraph(
            ax,
            0.06,
            0.885,
            "These modes are easiest to understand with denser chords. The same logic applies to triads, but seventh "
            "and ninth forms show why the modes exist.",
            96,
            11,
        )
        step_grid(
            ax,
            0.06,
            0.74,
            "4 notes: C-E-G-B, NMOD CONV",
            ["C", "B", "E", "G", "C", "B", "E", "G"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.59,
            "5 notes: C-E-G-B-D, NMOD DIVR",
            ["G", "E", "B", "C", "D", "G", "E", "B"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.44,
            "5 notes: C-E-G-B-D, NMOD 3RDU",
            ["C", "G", "D", "C", "G", "D"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.29,
            "5 notes: C-E-G-B-D, NMOD 3RDD",
            ["D", "G", "C", "D", "G", "C"],
            colors,
        )
        chord_stack(
            ax,
            0.64,
            0.72,
            "NMOD STAK",
            ["C", "C+"],
            {"C": colors["C"], "C+": "#f5dfaa"},
        )
        chord_stack(ax, 0.78, 0.72, "NMOD BLDR", ["C", "E", "G", "B"], colors)
        paragraph(
            ax,
            0.58,
            0.49,
            "CONV alternates outside-in. DIVR starts near the middle and moves outward. 3RDU and 3RDD stride by two "
            "held-note positions, so they create larger interval jumps before wrapping.",
            45,
            10.5,
        )
        paragraph(
            ax,
            0.58,
            0.30,
            "STAK emits the selected note plus the octave above. BLDR progressively adds held notes into a growing "
            "stack. These are generated by NMOD itself, separate from CHRD and CPRO.",
            45,
            10.5,
        )
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "OCTA and OMOD change the lanes")
        paragraph(
            ax,
            0.06,
            0.885,
            "OCTA creates octave lanes. NMOD walks inside a lane; OMOD decides which lane is used next when the note "
            "pattern wraps or changes direction.",
            96,
            11,
        )
        step_grid(
            ax,
            0.06,
            0.73,
            "OCTA 2, OMOD UP, NMOD UP",
            ["C", "E", "G", "C+", "E+", "G+", "C", "E"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.56,
            "OCTA 2, OMOD DOWN, NMOD UP",
            ["C+", "E+", "G+", "C", "E", "G", "C+", "E+"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.39,
            "OCTA 2, OMOD ALT, NMOD UP",
            ["C", "E", "G", "C+", "E+", "G+", "E+", "C+"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.22,
            "OCTA 2, OMOD RAND, NMOD UP",
            ["C+", "E+", "G+", "C", "E", "G", "C+", "E+"],
            colors,
        )
        paragraph(
            ax,
            0.58,
            0.73,
            "OMOD UP wraps from the top lane back to the bottom lane. OMOD DOWN starts from the upper lane and wraps "
            "downward.",
            44,
            10.5,
        )
        paragraph(
            ax,
            0.58,
            0.52,
            "OMOD ALT reverses lane direction at the end, so it behaves like BOTH when paired with NMOD UP.",
            44,
            10.5,
        )
        paragraph(
            ax,
            0.58,
            0.35,
            "OMOD RAND chooses a lane when the current NMOD pass completes. If NMOD is also RAND, each sounding step "
            "can choose both note and lane.",
            44,
            10.5,
        )
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "Timing and probability layers")
        paragraph(
            ax,
            0.06,
            0.885,
            "After pitch selection, the ARP applies timing and probability layers. These do not change what NMOD and "
            "OMOD mean, but they can hide, repeat, replace, or widen individual steps.",
            96,
            11,
        )
        step_grid(
            ax,
            0.06,
            0.73,
            "Pitch engine: OCTA 1, NMOD UP",
            ["C", "E", "G", "C", "E", "G"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.58,
            "RHYT 0-0 masks the middle step",
            ["C", "-", "G", "C", "-", "G"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.43,
            "REPE 2 repeats before advancing",
            ["C", "C", "E", "E", "G", "G"],
            colors,
        )
        step_grid(
            ax,
            0.06,
            0.28,
            "LENG 4 resets the sequence counter",
            ["C", "E", "G", "C", "C", "E", "G", "C"],
            colors,
        )
        rows = [
            ("display", "effect"),
            ("CHRD", "max chord size for CPRO"),
            ("CPRO", "chance to make a chord"),
            ("BASS", "use the lowest held note"),
            ("SWAP", "use a random held note"),
            ("RATC", "max ratchet burst size"),
            ("RPRO", "chance to ratchet"),
            ("LOCK", "reuse random choices"),
        ]
        setting_table(ax, 0.58, 0.75, rows, (0.13, 0.28, 0.0), 0.047)
        paragraph(
            ax,
            0.58,
            0.30,
            "RHYT advances its own 0/- pattern on silent and sounding steps. LENG resets the sequence after the selected "
            "number of steps, which is why odd LENG values against even RHYT values create longer-feeling cycles.",
            43,
            10.5,
        )
        pdf.savefig(fig)
        plt.close(fig)

    print(OUT)


if __name__ == "__main__":
    main()

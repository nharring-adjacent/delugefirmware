#!/usr/bin/env python3
"""Generate a compact 7Seg oscillator/filter guide PDF."""

from __future__ import annotations

import os
import textwrap
from pathlib import Path

os.environ.setdefault("MPLCONFIGDIR", "/private/tmp/mpl")

import matplotlib.pyplot as plt
from matplotlib.backends.backend_pdf import PdfPages
from matplotlib.patches import FancyBboxPatch, Rectangle


OUT = Path(__file__).with_name("oscillator_filter_7seg_guide.pdf")

BG = "#f7f5ef"
INK = "#222222"
MUTED = "#5f5a50"
GRID = "#d8d1c3"
OSC = "#d9b75f"
FILTER = "#6fa6a0"
MOD = "#9b83bd"
MONO = "DejaVu Sans Mono"
SANS = "DejaVu Sans"


def wrap(text: str, width: int) -> list[str]:
    return textwrap.wrap(text, width=width)


def page(pdf: PdfPages, title: str):
    fig = plt.figure(figsize=(11, 8.5), facecolor=BG)
    ax = fig.add_axes([0, 0, 1, 1])
    ax.set_axis_off()
    ax.set_xlim(0, 1)
    ax.set_ylim(0, 1)
    ax.text(0.055, 0.94, title, fontsize=22, fontweight="bold", color=INK, family=SANS)
    ax.text(
        0.945,
        0.035,
        "7Seg strings checked against src/deluge/gui/l10n/seven_segment.json and menu source",
        ha="right",
        fontsize=8,
        color=MUTED,
        family=SANS,
    )
    return fig, ax


def para(ax, x, y, text, width=88, fs=10.5, leading=0.029, color=INK):
    lines = wrap(text, width)
    for i, line in enumerate(lines):
        ax.text(
            x, y - i * leading, line, fontsize=fs, color=color, family=SANS, va="top"
        )
    return y - len(lines) * leading


def chip(ax, x, y, text, fc="#fffdfa", w=None, fs=10):
    w = w or max(0.058, 0.023 + 0.0105 * len(text))
    h = 0.038
    patch = FancyBboxPatch(
        (x, y - h / 2),
        w,
        h,
        boxstyle="round,pad=0.005,rounding_size=0.006",
        linewidth=1,
        edgecolor=GRID,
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


def chip_flow(ax, x, y, labels, fc, max_x=0.94):
    for text in labels:
        w = max(0.058, 0.023 + 0.0105 * len(text))
        if x + w > max_x:
            x = 0.06
            y -= 0.052
        x += chip(ax, x, y, text, fc=fc, w=w) + 0.012
    return y


def table(
    ax, x, y, rows, col_widths, row_h=0.055, fs=9.6, max_lines=2, wrap_widths=None
):
    wrap_widths = wrap_widths or [14 if i == 0 else 31 for i in range(len(col_widths))]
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
            family = MONO if c == 0 else SANS
            for i, line in enumerate(wrap(text, wrap_widths[c])[:max_lines]):
                ax.text(
                    xx + 0.012,
                    yy - 0.021 - i * 0.020,
                    line,
                    va="center",
                    fontsize=fs,
                    family=family,
                    color=INK,
                )


def signal_diagram(ax, x, y, labels):
    for i, label in enumerate(labels):
        xx = x + i * 0.18
        chip(ax, xx, y, label, fc="#fffdfa", w=0.105)
        if i < len(labels) - 1:
            ax.annotate(
                "",
                xy=(xx + 0.155, y),
                xytext=(xx + 0.112, y),
                arrowprops=dict(arrowstyle="->", lw=1.4, color=MUTED),
            )


def main() -> None:
    with PdfPages(OUT) as pdf:
        fig, ax = page(pdf, "OSC1 / OSC2 TYPE choices")
        y = para(
            ax,
            0.06,
            0.875,
            "On a 7Seg unit, start in OSC1 or OSC2 and use TYPE to choose the source. The two oscillators share the "
            "same core list; DX7 is only available from OSC1 when the sound is not a kit row.",
            94,
            11,
        )
        ax.text(
            0.06, y - 0.018, "TYPE values", fontsize=14, fontweight="bold", family=SANS
        )
        chip_flow(
            ax,
            0.06,
            y - 0.07,
            [
                "SINE",
                "TRIA",
                "SQUA",
                "ASQUARE",
                "SAW",
                "ASAW",
                "PD",
                "Wavefolder",
                "WAVETABLE",
                "HSAW",
                "SSAW",
                "SAMP",
                "DX7",
                "IN",
                "INL",
                "INR",
                "INLR",
            ],
            OSC,
        )
        rows = [
            ("TYPE", "what it does", "main extra controls"),
            (
                "SINE",
                "pure tone, best for subs and filter tests",
                "PULSE WIDTH bends it via sync-style shaping",
            ),
            (
                "TRIA",
                "soft triangle with fewer highs than SQUA/SAW",
                "PULSE WIDTH reshapes it via sync-style shaping",
            ),
            (
                "SQUA",
                "digital square; PULSE WIDTH turns it into pulse",
                "PULSE WIDTH is pulse duty/width",
            ),
            (
                "ASQUARE",
                "analog-flavored square/pulse",
                "PULSE WIDTH changes analog pulse width",
            ),
            ("SAW", "bright digital saw", "PULSE WIDTH gives sync-style saw shaping"),
            ("ASAW", "analog-flavored saw", "PULSE WIDTH gives sync-style saw shaping"),
            (
                "PD",
                "CZ-style phase distortion oscillator",
                "SHPE chooses shape; PULSE WIDTH is DCW depth",
            ),
        ]
        table(
            ax,
            0.06,
            0.56,
            rows,
            (0.15, 0.37, 0.35),
            0.052,
            fs=9.0,
            max_lines=2,
            wrap_widths=[13, 32, 34],
        )
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "TYPE choices continued")
        para(
            ax,
            0.06,
            0.875,
            "These TYPE values either load external material, create multi-oscillator stacks, or use live input. "
            "They are where the reused oscillator controls matter most.",
            94,
            11,
        )
        rows = [
            ("TYPE", "what it does", "main extra controls"),
            (
                "Wavefolder",
                "sine driven into a wavefolder",
                "PULSE WIDTH is fold; Wave-index is DC offset",
            ),
            (
                "WAVETABLE",
                "plays a loaded wavetable",
                "Wave-index scans position; PULSE WIDTH can sync-shape",
            ),
            (
                "HSAW",
                "9-saw stack with centre saw retained; now with analog drift",
                "PULSE WIDTH is detune spread; Wave-index is density; DRFT param in menu",
            ),
            (
                "SSAW",
                "7-saw stack with centre saw plus side pairs",
                "PULSE WIDTH is detune; Wave-index is side mix",
            ),
            (
                "SAMP",
                "sample oscillator",
                "sample browser/start/end/repeat/speed controls",
            ),
            (
                "DX7",
                "DX7 engine, OSC1 only outside kit rows",
                "opens DX7 edit/browser path",
            ),
            ("IN/INL/INR/INLR", "live input source", "labels depend on detected input"),
        ]
        table(
            ax,
            0.06,
            0.74,
            rows,
            (0.22, 0.33, 0.34),
            0.058,
            fs=9.2,
            max_lines=2,
            wrap_widths=[18, 29, 31],
        )
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "What Wave-index and PULSE WIDTH mean")
        para(
            ax,
            0.06,
            0.875,
            "These two controls are reused by several oscillator engines. The display label stays the same, but the "
            "sound engine interprets the value differently for each TYPE.",
            94,
            11,
        )
        ax.text(
            0.06,
            0.765,
            "Overloaded controls",
            fontsize=14,
            fontweight="bold",
            family=SANS,
        )
        rows = [
            ("TYPE", "PULSE WIDTH", "Wave-index"),
            (
                "PD",
                "DCW amount: more phase warp / stronger CZ tone",
                "not used; use SHPE for SAW/SQR/PULS/SPLS/RSAW/RTRI/RTRP",
            ),
            (
                "Wavefolder",
                "fold amount: from near sine to many folds",
                "DC offset before folding; nonzero adds asymmetric/even harmonics",
            ),
            (
                "HSAW",
                "detune spread for the 9 saws; analog drift added",
                "density: centre only to side pairs; DRFT param in menu",
            ),
            (
                "SSAW",
                "detune amount for the side pairs",
                "side mix: centre only to all seven saws; centre remains",
            ),
            (
                "WAVETABLE",
                "sync-style shaping when applicable",
                "wavetable position scan",
            ),
            ("SQUA", "pulse duty/width", "not used"),
            (
                "SINE/TRIA/SAW/ASAW",
                "sync-style reshape when moved from zero",
                "not used",
            ),
        ]
        table(
            ax,
            0.06,
            0.72,
            rows,
            (0.20, 0.34, 0.39),
            0.063,
            fs=8.6,
            max_lines=3,
            wrap_widths=[18, 29, 33],
        )
        ax.text(
            0.06,
            0.18,
            "Other per-oscillator controls",
            fontsize=14,
            fontweight="bold",
            family=SANS,
        )
        chip_flow(ax, 0.06, 0.13, ["TYPE", "TRANSPOSE", "SHPE", "Retrigger phase"], OSC)
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "OMIX and source routing")
        para(
            ax,
            0.06,
            0.875,
            "After OSC1 and OSC2 are chosen, OMIX sets how much source reaches the filter path. This page is just the "
            "short routing picture; the per-TYPE tone controls are on the previous pages.",
            94,
            11,
        )
        ax.text(0.06, 0.74, "OMIX", fontsize=14, fontweight="bold", family=SANS)
        para(
            ax,
            0.06,
            0.70,
            "OMIX is where the levels combine: Osc* level for OSC1 and OSC2, MOD1 and MOD2 levels in FM contexts, "
            "NOISE, and SYNC. SYNC hard-syncs one oscillator relationship; NOISE adds a separate noise source.",
            88,
            10.5,
        )
        signal_diagram(ax, 0.12, 0.42, ["OSC1", "OSC2", "OMIX", "FLTR"])
        para(
            ax,
            0.06,
            0.27,
            "In FM synth mode the normal oscillator TYPE selector is not the main sound source: MOD1/MOD2 and DX/FM "
            "editing take over more of the voice structure. In subtractive mode, OSC1 and OSC2 feed OMIX, then FLTR.",
            94,
            10.5,
            color=MUTED,
        )
        pdf.savefig(fig)
        plt.close(fig)

        fig, ax = page(pdf, "FLTR: LPF, HPF, and ROUT")
        para(
            ax,
            0.06,
            0.875,
            "FLTR contains LPF, HPF, and ROUT. Each filter has MODE, Frequency, Resonance, and Morph. ROUT matters "
            "when both filters are active.",
            94,
            11,
        )
        ax.text(
            0.06, 0.765, "LPF MODE values", fontsize=14, fontweight="bold", family=SANS
        )
        chip_flow(
            ax,
            0.06,
            0.715,
            ["LA12", "LA24", "Drive", "FRMT", "COMB", "PHSR", "SV_B", "SV_N", "OFF"],
            FILTER,
        )
        ax.text(
            0.06, 0.62, "HPF MODE values", fontsize=14, fontweight="bold", family=SANS
        )
        chip_flow(
            ax, 0.06, 0.57, ["FRMT", "PHSR", "SV_B", "SV_N", "HP_L", "OFF"], FILTER
        )
        rows = [
            ("MODE", "what Morph tends to do"),
            (
                "LA12 / LA24 / Drive",
                "ladder low-pass family; Drive is the driven ladder option",
            ),
            ("HP_L", "high-pass ladder option in HPF"),
            ("FRMT", "formant filter; morphs through 5 vowels (U-O-A-E-I)"),
            ("COMB", "comb color in LPF; Morph behaves as damping"),
            ("PHSR", "phaser-style filter color"),
            ("SV_B / SV_N", "state-variable band-pass or notch"),
        ]
        table(ax, 0.06, 0.47, rows, (0.19, 0.42), 0.052)
        ax.text(0.72, 0.47, "ROUT", fontsize=14, fontweight="bold", family=SANS)
        chip(ax, 0.72, 0.41, "HPF2LPF", fc=MOD, w=0.115)
        chip(ax, 0.84, 0.41, "LPF2HPF", fc=MOD, w=0.115)
        chip(ax, 0.72, 0.35, "PARALLEL", fc=MOD, w=0.135)
        para(
            ax,
            0.72,
            0.25,
            "HPF2LPF and LPF2HPF are serial. PARALLEL runs both paths beside each other, which keeps more of the "
            "original body while adding the filtered bands.",
            32,
            10,
            color=MUTED,
        )
        pdf.savefig(fig)
        plt.close(fig)

    print(OUT)


if __name__ == "__main__":
    main()

# External Brief 06 — C++ DSP Resource Catalog for Embedded ARM (Deluge)

**Scope:** Annotated catalog of C++/DSP resources for rebuilding the Deluge as a performance synth on a ~400 MHz ARM Cortex-A9 (RZ/A1L), fixed-point Q1.31 internal path, audio at 44.1 kHz rendered in <=128-sample blocks, 1 MB internal SRAM + 64 MB SDRAM. Seed list is BillyDM's **awesome-audio-dsp** (now on Codeberg: https://codeberg.org/BillyDM/awesome-audio-dsp ; GitHub mirror: https://github.com/BillyDM/awesome-audio-dsp), with its `sections/*.md` files fetched and mined, then reorganized for our constraints.

**Constraints that shape every recommendation below**
- Cortex-A9 has NEON SIMD but its FPU is *not* fully pipelined for scalar doubles; single-precision `float` is fine, `double` is ~slow. Deluge currently runs a Q1.31 fixed-point audio path — prefer integer/fixed math or `float`, avoid `double` in inner loops.
- No huge program/RAM budget: favor header-only, small, dependency-free, permissively-licensed (MIT/BSD/public-domain) code we can vendor.
- Small blocks (<=128) mean per-block setup must be cheap; per-sample branchy code dominates. Denormals matter (Cortex-A9 VFP can trap-to-software on subnormals — set FZ/flush-to-zero or stay fixed-point).
- License hygiene: the firmware is GPLv3 community fork. GPL-compatible is fine; note any code that is *not* (e.g. some JUCE-GPL modules are fine, but commercial-only is not).

> SOURCE NOTE: awesome-audio-dsp has migrated to Codeberg (https://codeberg.org/BillyDM/awesome-audio-dsp; the GitHub repo is now a read-only mirror). The README is just a top-level index; real entries live in `sections/*.md` (CODE_LIBRARIES, TECHNICAL_READING, ELECTRONICS_AND_EMBEDDED, DSP_COOKBOOKS, FREE_ONLINE_TEXTBOOKS_AND_COURSES, SOFTWARE_OPTIMIZATION, etc.). Those section files were fetched and mined for this brief; entries marked **[AAD]** are confirmed present in the list as of fetch. Canonical paper/book URLs were cross-checked against their primary hosts.

---

## (a) Band-limited oscillators / antialiasing  ★ highest value

| Resource | URL | License | Relevance to Deluge |
|---|---|---|---|
| **PolyBLEP oscillators (Martin Finke, "Making Audio Plugins")** | http://www.martin-finke.de/blog/articles/audio-plugins-018-polyblep-oscillator/ | code public/MIT-ish | ★ The pragmatic choice: 2-point PolyBLEP saw/square/tri is ~10 mul/add per sample, no tables, easy in Q1.31 or float. Best cost/quality for our oscillator count. |
| **PolyBLEP / minBLEP theory (Eli Brandt, "Hard Sync Without Aliasing")** | https://www.cs.cmu.edu/~eli/papers/icmc01-hardsync.pdf | paper | ★ Canonical minBLEP reference for hard-sync (a target feature). minBLEP = table of band-limited step residual; heavier than PolyBLEP but cleaner for sync. |
| **DPW (Differentiated Parabolic Waveform) — Valimaki/Huovilainen** | https://www.researchgate.net/publication/3457765 (Välimäki, "Discrete-Time Synthesis of the Sawtooth Waveform with Reduced Aliasing") | paper | DPW: integrate a polynomial then differentiate; cheaper than BLIT, decent for saw. Good fixed-point fallback. |
| **EPTR / "Antialiasing oscillators" survey (Välimäki & Huovilainen, IEEE SPM 2007)** | https://www.dafx.de/ (search "Oscillator Algorithms for Music Synthesis") | paper | Survey comparing BLIT/BLEP/DPW/wavetable cost vs alias — the map for picking per-waveform strategy. |
| **mi-Ugens / Mutable Instruments `stmlib` + `plaits`** | https://github.com/pichenettes/eurorack | **MIT** | ★★ Gold mine: fixed-point-friendly, written for STM32 Cortex-M4 (no FPU luxury). `plaits/dsp/oscillator/*` has variable-shape, harmonic, wavetable, VOSIM, formant, string, modal oscillators. Directly portable in spirit; our A9 is faster than their M4. |
| **`Polyblep` in Surge XT** | https://github.com/surge-synthesizer/surge | **GPLv3** | GPLv3-compatible, production-grade modern/classic oscillators, wavetable engine, antialiased shapers. Reference, not a drop-in (uses double in places). |
| **[AAD] Gamma (Lance Putnam)** | https://github.com/LancePutnam/Gamma | MIT | Generic C++ synthesis/processing lib; readable band-limited oscillators and units. Study-grade. |
| **[AAD] Soundpipe (Paul Batchelor)** | https://github.com/PaulBatchelor/Soundpipe | MIT | Lightweight C DSP modules (oscillators, FX) ported from Csound — small, portable, good for embedded vendoring. |
| **[AAD] SST Oscillators (Surge Synth Team)** | https://github.com/surge-synthesizer/sst-oscillators-mit | **MIT** | ★ The Surge oscillator algorithms re-released MIT (classic/modern/wavetable/string). Production-grade and license-clean to vendor — strong alternative to GPL Surge. See also sst-filters / sst-waveshapers / sst-effects / sst-basic-blocks. |
| **[AAD] mi-plaits-dsp** | https://github.com/sourcebox/mi-plaits-dsp-rs | MIT | A maintained port of Mutable Plaits DSP (Rust); useful as a clean reference for the Plaits oscillator models even if we vendor the original C++. |
| **[AAD] "The Design of the Roland Juno DCO" (thea.codes)** | https://blog.thea.codes/the-design-of-the-juno-dco/ | article | ★ Beautiful, simple explanation of a DCO oscillator — a great template for a low-cost, clean classic-poly oscillator voice. |
| **[AAD] Reaktor 6 DSP Articles (Native Instruments)** | https://www.native-instruments.com/en/products/komplete/synths/reaktor-6/dsp-articles/ | articles | Vadim Zavalishin's NI articles — companion to "Art of VA Filter Design"; oscillator/filter/modulation techniques. |
| **[AAD] Maximilian** | https://github.com/micknoise/Maximilian | MIT-ish | Comprehensive C++ DSP collection (oscillators, FX, granular) — broad study reference. |

## (b) Filters — SVF, ladder, ZDF/TPT  ★ highest value

| Resource | URL | License | Relevance |
|---|---|---|---|
| **[AAD] Zavalishin, "The Art of VA Filter Design" (v2.1.2)** | https://www.discodsp.net/VAFilterDesign_2.1.2.pdf (mirror: NI PDF) | free PDF/book | ★★ THE reference for ZDF/TPT topology-preserving transform filters: trapezoidal-integrator SVF, ladder, one-poles, zero-delay feedback resolution. Stable at high cutoff/Q, modulation-friendly — exactly what a VA performance synth needs. This is the exact link the awesome-audio-dsp list uses. |
| **[AAD] Cytomic / Andrew Simper technical papers** | https://cytomic.com/technical-papers/ → https://cytomic.com/files/dsp/SvfLinearTrapOptimised2.pdf , DynamicSmoothing.pdf | papers (code freely usable) | ★★ The optimised linear-trapezoidal SVF — one coefficient set yields LP/BP/HP/notch/peak/shelf simultaneously, ~handful of mul/add, drift-free. `SvfLinearTrapOptimised2` even provides drop-in biquad replacements. Best single filter to standardize on. Also "Dynamic Smoothing" for cheap parameter de-zippering. BillyDM explicitly recommends SVF over direct-form biquad (better with single-precision). |
| **Huovilainen Moog ladder model** | https://www.dafx.de/ "Non-Linear Digital Implementation of the Moog Ladder Filter" (Huovilainen 2004) | paper | ★ The classic 4-pole tanh-saturated ladder; Deluge already ships a Moog ladder — this is the literature backing for self-oscillation + nonlinearity. |
| **`oversample`-free ladder variants / DAFx ladder roundup (Stilson & Smith, Stinchcombe)** | https://ccrma.stanford.edu/~stilti/papers/moogvcf.pdf | paper | Cheaper ladder approximations; useful when oversampling budget is tight. |
| **[AAD] MoogLadders (Dimitri Diakopoulos)** | https://github.com/ddiakopoulos/MoogLadders | **public domain/Unlicense** | ★ A single repo collecting ~8 digital Moog-ladder implementations (Huovilainen, Stilson, Krajeski, Improved, RKSimulation, etc.) side by side — ideal A/B reference for tuning the Deluge ladder's character vs cost. |
| **TanH/ladder + SVF C++ from `Vital`/`vital-dsp`** | https://github.com/mtytel/vital | **GPLv3** | GPLv3 modern filter implementations (incl. comb, formant, dirty/clean SVF). Good study; heavier (SIMD float). |
| **`DSP` headers in JUCE (`StateVariableTPTFilter`, `LadderFilter`)** | https://github.com/juce-framework/JUCE | GPL/commercial dual | TPT SVF + Zavalishin-style ladder, readable; GPL path usable for us. Float-only. |
| **musicdsp.org filter archive** | https://www.musicdsp.org/en/latest/Filters/index.html | mixed/public | Dozens of compact, fixed-point-amenable filter snippets (Chamberlin SVF, RBJ biquads, one-poles). First stop for tiny implementations. |
| **[AAD] RBJ Audio EQ Cookbook (Robert Bristow-Johnson)** | https://www.w3.org/TR/audio-eq-cookbook/ | public | Canonical biquad coefficient formulas for shelves/EQ/peaking — needed for the FX/EQ section. |
| **[AAD] chowdsp_wdf (Jatin Chowdhury)** | https://github.com/Chowdhury-DSP/chowdsp_wdf | **BSD-3** | ★ Header-only real-time Wave Digital Filter library for modeling actual analog filter/circuit topologies — the path to authentic "circuit" filter character (Sallen-Key, diode clippers) if CPU allows. Heavier than SVF; reserve for one signature filter. |

## (c) Wavetable & interpolation

| Resource | URL | License | Relevance |
|---|---|---|---|
| **Nigel Redmon (earlevel) wavetable oscillator series** | https://www.earlevel.com/main/2012/05/04/a-wavetable-oscillator-part-1/ | code MIT-ish | ★ Best tutorial on mip-mapped band-limited wavetables (one table per octave/partial budget) + how to build them with FFT. Maps cleanly to phase-accumulator + Q-format read. |
| **Olli Niemitalo, "Polynomial Interpolators for High-Quality Resampling"** | http://yehar.com/blog/wp-content/uploads/2009/08/deip.pdf | paper/public | ★ The interpolation bible: which 4-point/6-point cubic/Hermite/optimal kernels give best alias-for-cost. Choose interpolation per CPU budget. |
| **Mutable `plaits` wavetable + `stmlib` `interpolation.h`** | https://github.com/pichenettes/eurorack/blob/master/stmlib/dsp/interpolation.h | **MIT** | ★★ Tiny, fixed-point linear/cubic interpolation helpers already tuned for embedded; directly reusable. |
| **Surge wavetable engine / `.wt` format** | https://github.com/surge-synthesizer/surge | **GPLv3** | Mature wavetable file format + morphing engine; reference for table layout and a huge free wavetable library. |
| **WaveEdit / WaveEditOnline tables (Synthtech)** | https://waveeditonline.com/ | CC0 content | Free CC0 wavetable content to ship; pairs with the E370/E352 256-frame format. |

## (d) FM / Phase Modulation

| Resource | URL | License | Relevance |
|---|---|---|---|
| **`msfa` / Dexed DX7 engine (Raph Levien)** | https://github.com/asb2m10/dexed (engine: https://github.com/google/music-synthesizer-for-android) | **Apache-2.0 (msfa)** / GPLv3 (Dexed) | ★★ Deluge already has a 6-op DX7 engine in `dsp/dx/`; `msfa` is the canonical, well-optimized, integer-leaning source. Reference for sine table size, exp/log lookup, op feedback. |
| **Chowning, "The Synthesis of Complex Audio Spectra by Means of FM" (1973)** | https://web.eecs.umich.edu/~fessler/course/100/misc/chowning-72-tso.pdf | paper | The original FM theory — ratios, modulation index, sideband prediction. Needed to design operator routing UI. |
| **"Phase Distortion / Phase Modulation" notes (earlevel)** | https://www.earlevel.com/main/category/fm/ | code/public | Practical PM (true PM vs FM), feedback, and aliasing in digital FM — guides band-limiting of high-index operators. |
| **Yamaha exp/log table technique (sine + log-domain mul)** | (covered in msfa source `sin.cc`, `exp2.cc`) | Apache-2.0 | The trick that makes 6-op FM cheap: do all gain in log domain, one sine LUT. Essential for our voice count. |

## (e) Physical modeling / waveguides  ★ high value (target feature)

| Resource | URL | License | Relevance |
|---|---|---|---|
| **Julius O. Smith III — "Physical Audio Signal Processing" (PASP) + CCRMA** | https://ccrma.stanford.edu/~jos/pasp/ | free online book | ★★ THE reference: digital waveguides, Karplus-Strong extensions, commuted synthesis, modal, fractional-delay tuning (all-pass/Lagrange). Whole vocabulary for the string/wind/membrane voices. |
| **Karplus-Strong / EKS (Jaffe-Smith extensions)** | https://ccrma.stanford.edu/~jos/pasp/Extended_Karplus_Strong_Algorithm.html | free | ★ Cheapest plausible "real instrument" voice: a delay line + lowpass + fractional-delay tuning. Trivial in Q1.31 with a circular buffer in SDRAM. |
| **Mutable `elements` / `rings` (modal + Karplus + sympathetic)** | https://github.com/pichenettes/eurorack/tree/master/rings | **MIT** | ★★ Production embedded modal resonator + string models on Cortex-M4; the most directly portable physical-model code we can vendor. `rings/dsp/string.h`, `resonator.h`. |
| **STK (Synthesis ToolKit, Perry Cook / Gary Scavone)** | https://github.com/thestk/stk | **MIT-style (STK license, permissive)** | ★ Reference C++ implementations of Clarinet/Flute/Bowed/Plucked/Modal/Mandolin/Brass. Float, double in places — port the algorithms, not the classes. |
| **JOS "Digital Waveguide" fractional delay (Lagrange / Thiran allpass)** | https://ccrma.stanford.edu/~jos/Interpolation/ | free | Tuning the delay line precisely without huge tables — needed for in-tune strings/winds. |

## (f) Wavefolding / saturation / oversampling  ★ high value

| Resource | URL | License | Relevance |
|---|---|---|---|
| **Parker, Zavalishin, Le Bivic — "Antiderivative Antialiasing (ADAA) for memoryless nonlinearities" (DAFx-16)** | https://www.dafx.de/paper-archive/2016/dafx2016_submission_41.pdf | paper | ★★ The modern way to get clean waveshaping/wavefolding without 8x oversampling — first/second-order antiderivative trick. Huge CPU win on A9 for distortion/folder/saturator. |
| **"Virtual Analog Wavefolder" (Esqueda/Bilbao/Välimäki)** | https://www.dafx.de/ (search "wavefolder") | paper | Buchla/Serge-style folder modeling + ADAA — directly relevant to the experimental/eurorack folder voice. |
| **`tanh`/cheap saturator approximations (musicdsp + Vadim notes)** | https://www.musicdsp.org/en/latest/Effects/ | mixed/public | Padé/rational `tanh` approximations for fixed-point soft clip without `std::tanh` (which is expensive on A9). |
| **HIIR — Laurent de Soras polyphase halfband oversampling library** | http://ldesoras.free.fr/prod.html#src_hiir | **WTFPL/public-ish** | ★ Drop-in 2x/4x polyphase IIR/FIR up/downsamplers, very efficient — the standard for adding oversampling around the few nonlinear blocks that still need it. |
| **Oversampling overview (earlevel / Vadim TPT oversampling)** | https://www.earlevel.com/main/2016/09/29/double-precision-or-single/ | public | Guidance on where oversampling actually pays vs ADAA, given our cycle budget. |

## (g) Fixed-point & embedded DSP + ARM (NEON / Cortex-A9)  ★★ critical category

| Resource | URL | License | Relevance |
|---|---|---|---|
| **CMSIS-DSP (Arm)** | https://github.com/ARM-software/CMSIS-DSP | **Apache-2.0** | ★★ Arm's own optimized fixed-point (Q7/Q15/Q31) and float DSP: biquads, FIR/IIR, FFT, vector ops, with NEON paths. Q31 maps 1:1 to our Q1.31 audio path. First place to look for any primitive. Note: tuned for Cortex-M but Q31 kernels and FFT are reusable; NEON variants exist. |
| **Arm Cortex-A Series Programmer's Guide / NEON Programmer's Guide** | https://developer.arm.com/documentation/den0018/latest (NEON) ; https://developer.arm.com/architectures/instruction-sets/intrinsics (intrinsics) | docs | ★★ How to actually vectorize: `arm_neon.h` intrinsics, `vqdmulhq_s32` (Q31 multiply!), saturating ops, load/store of 4-wide blocks. Process our <=128 blocks 4 samples at a time. |
| **Cortex-A9 denormal / flush-to-zero (VFP FPSCR FZ bit)** | https://developer.arm.com/documentation/ddi0388/latest (Cortex-A9 FPU/NEON TRM) | docs | ★ Set FZ (and default-NaN) in FPSCR to avoid subnormal slow-paths in any float feedback loop (reverbs, resonators). Or stay Q1.31 to sidestep entirely. |
| **`libfixmath` (Q16.16 fixed-point math lib)** | https://github.com/PetteriAimonen/libfixmath | **MIT** | Portable fixed-point `sin/exp/sqrt/atan` if we need transcendental in fixed format without a FPU hit. |
| **`gcem` / compile-time constexpr math** | https://github.com/kthohr/gcem | **Apache-2.0** | Build LUTs (sine, exp, curves) at compile time → store in flash, zero runtime init cost. Great for our tiny RAM. |
| **Mutable `stmlib` (dsp + utils)** | https://github.com/pichenettes/eurorack/tree/master/stmlib | **MIT** | ★★ The embedded-synth toolkit: `dsp/dsp.h` (fixed-point helpers, `Interpolate`, `SoftClip`, `SemitonesToRatio`), `dsp/units.h`, ring buffers — written for exactly our class of CPU. Highest practical reuse value. |
| **Daisy / `DaisySP`** | https://github.com/electro-smith/DaisySP | **MIT** | ★ Clean, modern C++ DSP modules (oscillators, filters, FX, physical models) targeted at Cortex-M7 audio. Float-based but readable and small; many blocks portable. |
| **block-processing / denormal discussion (Vadim, musicdsp)** | https://www.musicdsp.org/en/latest/Other/ | mixed | DC-offset injection / noise dithering tricks to kill denormals when staying in float. |
| **[AAD] Arm Cortex-A Series Programmer's Guide** | https://developer.arm.com/documentation/den0013/latest | docs | ★★ The exact doc the list cites for Cortex-A; covers cache, memory ordering, and NEON usage on A-profile cores like our A9. Pair with the den0018 NEON guide above. |
| **[AAD] BillyDM "Audio Software Optimization Tips"** | https://codeberg.org/BillyDM/awesome-audio-dsp/src/branch/main/content/AUDIO_SOFTWARE_OPTIMIZATION_TIPS.md | CC0-ish | ★★ Concise, directly-applicable checklist: avoid malloc/locks in audio thread, prefer block processing (8–1024 samples — we are at 128), multiply-by-reciprocal, LUTs sized to fit cache, SVF over biquad, single-precision floats, branch reduction. Maps 1:1 onto our render loop. |
| **[AAD] BillyDM "Fast-DSP-Approximations"** | https://github.com/BillyDM/Fast-DSP-Approximations | **public domain (CC0)** | ★ Public-domain fast approximations of expensive calls (exp/log/tanh/trig). Drop-in for our log-domain FM gain and saturators without `std::` transcendentals. |
| **[AAD] projet μ — "denormal" article (Yü Fang)** | https://mu.krj.st/denormal/ | tutorial | ★ Best single explainer of denormals + the FZ/flush-to-zero technique; even though ARM is less affected than x86, set FZ for parity in float feedback loops. |
| **[AAD] Agner Fog — Software Optimization Resources / Instruction Tables** | https://www.agner.org/optimize/ | docs | x86-centric but the methodology (latency/throughput thinking, avoiding stalls) transfers; reference when hand-tuning. |
| **[AAD] portable SIMD wrappers — highway / eve / MIPP / libsimdpp** | https://github.com/google/highway , https://github.com/jfalcou/eve , https://github.com/aff3ct/MIPP , https://github.com/p12tic/libsimdpp | Apache/BSD/MIT | If we want one codebase across NEON (device) and SSE/AVX (host sim/tests): these abstract intrinsics. highway has solid NEON support. Optional — hand-written `arm_neon.h` is usually tighter for fixed audio paths. |
| **[AAD] Compiler Explorer (godbolt) + llvm-mca** | https://godbolt.org/ | tool | ★ Verify the cross-compiler actually emits `vqdmulh`/NEON and inlines hot helpers for armv7-a+neon; indispensable when chasing cycles on the A9. |
| **[AAD] "What every programmer should know about memory" (Drepper)** | https://lwn.net/Articles/250967/ | free book | Cache behavior fundamentals — directly relevant to keeping voice state / wavetables in the A9's small L1/L2. |
| **[AAD] Ross Bencina — "Real-time audio programming 101"** | http://www.rossbencina.com/code/real-time-audio-programming-101-time-waits-for-nothing | article | ★ The canonical "what is and isn't allowed in the audio thread" primer; codifies the no-malloc/no-lock discipline our render path must keep. |
| **[AAD] C++ Real-Time Audio Programming with Bela (video series)** | https://www.youtube.com/playlist?list=PLCrgFeG6pwQmdbB6l3ehC8oBBZbatVoz3 | videos | ★ Embedded-audio-specific C++ course on the Bela (also an ARM board) — closest in spirit to our target; covers oscillators, filters, delay lines on real hardware. |
| **[AAD] MiniDexed (bare-metal DX7 on Raspberry Pi)** | https://github.com/probonopd/MiniDexed | GPLv3 | Proof that the Dexed/msfa 6-op engine runs polyphonically on a bare-metal ARM SoC — directly validates our `dsp/dx/` FM approach and a useful porting reference. |

## (h) Reverb / delay / FX

| Resource | URL | License | Relevance |
|---|---|---|---|
| **Sean Costello / Dattorro "Effect Design Part 1-3" (figure-of-eight / plate reverb)** | https://ccrma.stanford.edu/~dattorro/EffectDesignPart1.pdf | paper | ★ The plate-reverb topology used everywhere; modest delay-line count, fits SDRAM. Reference for a high-quality built-in reverb. |
| **Freeverb (Jezar) — Schroeder/Moorer comb+allpass** | https://github.com/sinshu/freeverb / https://ccrma.stanford.edu/~jos/pasp/Freeverb.html | public domain | ★ Dead-simple, cheap, public-domain reverb — good default/fallback. Watch denormals in the comb feedback. |
| **Mutable `clouds` (granular + reverb) / `plateau`** | https://github.com/pichenettes/eurorack/tree/master/clouds | **MIT** | ★ Embedded-proven reverb + granular FX; `clouds/dsp/fx/reverb.h` is a compact Dattorro-style reverb already running on STM32. |
| **[AAD] Signalsmith "Let's Write A Reverb"** | https://signalsmith-audio.co.uk/writing/2021/lets-write-a-reverb/ | article | ★ Modern, very clear FDN reverb tutorial (Householder/Hadamard mixing) — best step-by-step for a contemporary algorithmic reverb. |
| **[AAD] Valhalla DSP blog** | https://valhalladsp.com/blog/ | articles | Industry-leading-reverb design notes (diffusion, modulation, dark/bright tails) — design taste for the flagship reverb. |
| **[AAD] Freeverb3 DSP references** | https://freeverb3vst.osdn.jp/ref.shtml | link list | Large reverb-focused reference index (FDN, convolution, early reflections). |
| **JOS "Physical Audio…" delay-line + allpass chapters** | https://ccrma.stanford.edu/~jos/pasp/Delay_Lines.html | free | Foundations for chorus/flanger/delay with fractional-delay modulation. |
| **musicdsp.org Effects archive** | https://www.musicdsp.org/en/latest/Effects/index.html | mixed/public | Compact chorus/phaser/bitcrush/ring-mod snippets. |
| **[AAD] Signalsmith DSP** | https://github.com/Signalsmith-Audio/dsp | **MIT** | Header-only delay/modulation/spectral helpers (fractional delay lines, modulated all-pass) — clean source for chorus/flanger/delay. |
| **[AAD] r8brain-free-src / Zita-resampler / libsamplerate** | https://github.com/avaneev/r8brain-free-src ; https://github.com/...zita-resampler ; https://github.com/libsndfile/libsamplerate | MIT/various | High-quality sample-rate conversion if a sampler/oscillator needs offline resampling; overkill for the real-time path but useful for table generation. |

## (i) General references / textbooks

| Resource | URL | License | Relevance |
|---|---|---|---|
| **Julius O. Smith (CCRMA) — full free book set** | https://ccrma.stanford.edu/~jos/ (MUS, FoDSP, SASP, PASP, "Spectral Audio") | free online | ★★ Single most valuable reference corpus: filters, spectral, physical modeling, theory. Bookmark all four books. |
| **Will Pirkle — "Designing Software Synthesizer Plug-Ins in C++" & "Designing Audio Effect Plugins in C++"** | https://www.willpirkle.com/ (companion code: ASPiK / fxobjects) | books; code dual-lic (study) | ★ Practical, synth-architecture-oriented C++; VA filters, mod matrix, envelope/LFO design that maps to our Patcher. |
| **Zölzer (ed.) — "DAFX: Digital Audio Effects" (2nd ed.)** | https://www.dafx.de/DAFX_Book_Page_2nd_edition/ | book | ★ The effects reference (filters, nonlinear, time/freq, physical). Many chapters have MATLAB to port. |
| **DAFx conference paper archive** | https://www.dafx.de/paper-archive/ | papers | ★ Primary source for ADAA, antialiased oscillators, VA filters, wavefolders — most papers cited above live here. |
| **musicdsp.org (whole archive)** | https://www.musicdsp.org/ | mixed/public | ★ Snippet-level cookbook for nearly every block; ideal for tiny embedded implementations. |
| **The Audio Programmer / KVR DSP forum** | https://www.theaudioprogrammer.com/ ; https://www.kvraudio.com/forum/viewforum.php?f=33 | community | Practitioner Q&A; useful for "fast tanh on ARM" type problems. |
| **[AAD] Steven W. Smith — "The Scientist and Engineer's Guide to DSP"** | http://www.dspguide.com/ | free online | Best free from-scratch DSP fundamentals (convolution, FFT, filters) if onboarding new contributors. |
| **[AAD] Matthijs Hollemans — "Code Your Own Synth Plug-Ins With C++ and JUCE"** | https://www.theaudioprogrammer.com/synth-plugin-book | book | Modern, beginner-friendly synth-architecture walkthrough; light math, good for the overall voice/UI plumbing patterns. |
| **[AAD] DSPRelated / EarLevel / KVR / The Audio Programmer** | https://www.dsprelated.com/ ; https://www.earlevel.com/main/ ; https://www.kvraudio.com/forum/viewforum.php?f=33 ; https://www.theaudioprogrammer.com/ | community | The four practitioner hubs the list points at for blog-level technique and Q&A. |
| **[AAD] `awesome-audio-dsp` itself (seed list)** | https://codeberg.org/BillyDM/awesome-audio-dsp (mirror https://github.com/BillyDM/awesome-audio-dsp) | curated list | The master index this catalog was mined from; sections live under `sections/*.md`. Revisit for new entries. |

---

## Top recommendations (do these first)

1. **Vendor Mutable Instruments code (`stmlib`, `plaits`, `rings`, `elements`, `clouds`) — MIT.** ★★ It is the single richest, most directly portable, embedded-proven body of synth DSP (oscillators, modal/string physical models, fixed-point helpers, reverb) written for a *slower* CPU than ours. License (MIT) is GPLv3-compatible. This alone could supply 40% of the new sound engines.
2. **Standardize the filter on the Cytomic linear-trapezoidal SVF + Zavalishin TPT topology.** ★★ Cheap, stable under heavy modulation, gives all responses from one coefficient computation — ideal for a Virus-class VA.
3. **Use PolyBLEP for VA oscillators, minBLEP only for hard-sync, mip-mapped wavetables (earlevel method) for the wavetable engine.** ★ Best alias-per-cycle across the oscillator zoo.
4. **Adopt Antiderivative Antialiasing (ADAA) for all wavefolders/saturators**, falling back to HIIR 2x/4x oversampling only where ADAA is insufficient. ★ Saves the most CPU of any single technique on the A9.
5. **Lean on CMSIS-DSP (Q31) + `arm_neon.h` (`vqdmulhq_s32`) for the hot vector loops**, set VFP flush-to-zero, keep the audio path Q1.31. ★★ Matches existing Deluge format and the A9's strengths.
6. **Use `msfa` (Apache-2.0) as the authority for the FM engine** already present in `dsp/dx/` — log-domain gain + single sine LUT is what makes 6-op affordable at high polyphony.

## License watch-list
- **MIT/Apache/BSD/public-domain** (stmlib/plaits/rings/STK/DaisySP/CMSIS-DSP/msfa/libfixmath/Freeverb): safe to vendor into a GPLv3 firmware.
- **GPLv3** (Surge, Vital, JUCE-GPL): compatible with our GPLv3 fork but pulls whole-module licensing — prefer as *reference* unless we want the GPL obligation per-file.
- **Papers/books** (Zavalishin, Cytomic, JOS, DAFx, Pirkle, Zölzer): ideas/algorithms are free to implement; don't copy paywalled text/figures.
- Verify HIIR's exact license (historically WTFPL/very permissive) before shipping.

## Open verification items
- awesome-audio-dsp section files were fetched and mined ([AAD] entries confirmed). Re-check the Codeberg sections periodically for newly added libraries.
- Confirm CMSIS-DSP NEON paths build/help on Cortex-A9 specifically (it is M-profile-tuned; Q31 scalar kernels are safe regardless).
- Confirm exact licenses before vendoring: HIIR (historically WTFPL/very permissive), chowdsp_wdf (BSD-3), STK (custom permissive), msfa (Apache-2.0).
- Spot-check a few paper URLs for drift (DAFx paper-archive reorganizes periodically; Zavalishin/Cytomic links above match the awesome-audio-dsp list).

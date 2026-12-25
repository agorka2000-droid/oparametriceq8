# The sound, compared with the original

The original is the VST2 plug-in OParametricEQ8 (Delphi, 32-bit, the build of February 2011).

## How it was measured

A small 32-bit VST2 host loaded the original, set its parameters and recorded its impulse response,
32768 samples long: every filter type at several frequencies, gains, Qs and depths, and all bands
together, at 44.1, 48 and 96 kHz. The same settings went through this version. 1135 of the
responses, as levels at 16 frequencies each, are in `tests/original_responses.txt`, and
`opeq_sound_test` compares with them on every build.

## Result

The largest difference in dB, wherever the response is no more than 40 dB under its loudest point:

| Type | 2.5 kHz and up | 317 to 890 Hz | 46 Hz and lower |
|---|---|---|---|
| High-pass | 0.0007 | 0.016 | 0.37 |
| Low shelf | 0.0006 | 0.008 | 0.22 |
| Peak | 0.0006 | 0.024 | 0.29 |
| Notch | 0.0005 | 0.011 | 0.25 |
| High shelf | 0.0006 | 0.007 | 0.16 |
| Low-pass | 0.0005 | 0.012 | 0.74 |

(The columns are the band's frequency.) These are the worst cases, not the usual ones: they sit on
steep slopes and high resonances. More than 40 dB down, the difference is at most 0.21 % of the
loudest level.

The differences grow towards low frequencies about with the square of the frequency. That is what
rounding does to filter coefficients in single precision, which the original used; this version
computes in double precision. So at the bottom the original's bands sat slightly beside the
frequency they showed. That explanation fits the numbers but is not proven: the same formulas in
single precision leave differences of the same size, not the very same ones.

## What differs on purpose

- **Moving a control** glides over some milliseconds, and switching a type, a slope, a band, a
  snapshot or the bypass cross-fades. The original jumped, with clicks.
- **Double precision**, as above.
- **Frequencies are not rounded** to whole Hz.
- **Very steep shelves.** With low depth and high Q the original's shelves could resonate without
  limit or turn into NaN, that is, silence or noise until the plug-in was reloaded. Here the
  steepness stops at a Q of 4.
- **Frequencies near half the sample rate** stop at 49 % of it.
- **NaN or infinity in the input** is taken as silence and does not stay in the filters.
- **The spectrum** shows both channels; the original's showed the left one.
- **Snapshots** can be copied from any to any, and opening a preset leaves Bypass as it is.
- **Mono** tracks are supported.

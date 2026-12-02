# OpenAM-R2

A bi-timbral polysynth in the spirit of the Prophet Rev2. It plays Alan's Prophet '08 programs and reads the Rev2's
own SysEx program dumps.

Unofficial: not made, endorsed or supported by Sequential. Built on
[REEVES](https://github.com/swtdr34mz-afk/REEVES) by swtdr34mz (its engine, Rev2 SysEx reader and build pipeline).

## Building

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```
JUCE 8.0.9 comes from GitHub (or `-DOPENAMR2_JUCE_DIR=/path/to/JUCE`).

## Licence

MPL-2.0 (LICENSE), as REEVES. Fonts: Fira Sans and Anonymous Pro, SIL Open Font License (fonts/).

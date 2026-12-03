# OpenAM-R2 editor

The editor draws at 1864 x 714 (1:1 scale) and resizes in the host at a fixed aspect ratio. The window opens at
0.75. These pictures come from `OpenAMR2Shot`, which draws the editor without a window.

![FRONT page with program 2-001](screenshots/preview.png)

![FRONT page lit: the keys lit in a Rev2 photo, ARP, PLAY, 4 POLE, and CUTOFF on the display](screenshots/lit.png)

![EDIT page, Osc / Filter / Amp: every parameter with its own control and readout](screenshots/edit.png)

![EDIT page, LFO / Mod / FX: the four LFOs, the eight mod slots and the effect](screenshots/edit2.png)

![EDIT page, Seq / Arp / Global: both sequencers, the arpeggiator and the global settings](screenshots/edit3.png)

To make them again, run these from the repository root:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release -DOPENAMR2_SNAPSHOT=ON
cmake --build build --config Release --target OpenAMR2Shot
s=build/OpenAMR2Shot_artefacts/Release/OpenAMR2Shot
$s docs/screenshots/preview.png 1
$s docs/screenshots/lit.png 1 0 lit
$s docs/screenshots/edit.png 1 0 edit
$s docs/screenshots/edit2.png 1 0 edit2
$s docs/screenshots/edit3.png 1 0 edit3
```

The arguments are the file, then up to five numbers: the scale (0.75 is the default window, 2 a Retina screen),
the program (0 is 2-001), the layer to edit (0 is A, 1 is B), and a display page with its item. `lit` lights the
panel, and `edit`, `edit2` and `edit3` show the EDIT page's three views. Each run also runs the host and editor
checks in a home folder of its own, and exits with 1 when a check fails. The same arguments make the same file,
byte for byte.

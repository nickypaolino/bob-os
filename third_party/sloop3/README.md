SLOOP 3.4.4's voices, as published: github.com/isod89/sloop3-fm1, commit c49c4b9, GPL-3.0-only (LICENSE). One change: seven of the
engines' helpers are marked GB_HOT too (va.c osc; pd.c bend_set, wave; trio.c naive, pass, ring, hsync), so that they run from RAM with their callers.
`core/bass_slp.c` includes them for the BASS machine; the voice's envelope, glide and DIST there are the lines of its engine/sound.c.

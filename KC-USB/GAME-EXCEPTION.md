# The KC-USB game exception

> **Draft, to be checked by a lawyer before this repository is published.**

An additional permission under section 7 of the GNU General Public License, version 3 ("GPL").

The KC-USB firmware is licensed under the GPL. A game written with the KC API runs inside that firmware, and so,
under the GPL alone, it might count as a work based on the firmware. This permission makes clear that it does not.

**Additional permission.** As a special exception, the copyright holders of the KC-USB firmware give you
permission to write, build, use, share and sell a *KC API game* under terms of your choice, without the GPL's
conditions applying to that game.

A **KC API game** is a program that:

1. uses the firmware only through the KC API: it includes `studio/api/kc.h`, and through it nothing but what
   `kc.h` itself includes, and it reaches the firmware only by the calls `kc.h` provides; and
2. is built into a game file of its own (a `.kcg`, as `studio/api/Makefile` and KC Studio build it), which the
   firmware installs in its library, not linked into a firmware image.

Including `kc.h`, being built with it, and running on the firmware do not, by themselves, make a KC API game a work
based on the firmware.

The examples in `studio/api/examples/` are offered as starting points: you may copy them into a KC API game, in
whole or in part, under this same permission.

This permission does not cover changes to the firmware, to `kc.h` or to the KC API, nor code taken from the
firmware other than `kc.h` and the examples: those stay under the GPL. If you modify `kc.h`, you may extend this
permission to your version, but you are not obliged to do so; if you do not wish to, delete this permission from
your version.

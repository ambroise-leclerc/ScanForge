# Recording the viewer

Every picture and animation of the README comes from the program itself: it plays a scenario, with the gestures entering where
those of the window do, and records what the renderer of the window composes, page and Vulkan scene together.

```bash
build/bin/scanforge --size 1600x1000 --script docs/captures/hero.txt --record /tmp/hero
ffmpeg -framerate 30 -i /tmp/hero/hero/%05d.ppm -c:v libwebp_anim -quality 70 -loop 0 hero.webp
```

Recording is in real time: an animation shows the pace the window had. The images are uncompressed (4.6 MB each at
1600 x 1000), so record to a memory file system.

| Command | Effect |
| --- | --- |
| `open <file or URL>` | Opens a cloud, as the gallery does |
| `wait <seconds>` | Lets the viewer live |
| `settle <seconds>` | Waits, at most this long, until everything is loaded and the image has converged |
| `shot <name>` | Writes `<name>.ppm` |
| `begin <name> <images per second>`, `end` | Records `<name>/00000.ppm`, `00001.ppm`… while the next commands run |
| `drag <x0> <y0> <x1> <y1> <seconds> [button]` | A gesture on the scene, in CSS pixels; button 2 moves instead of turning |
| `wheel <x> <y> <amount> <seconds>` | Scrolls at a place: negative goes closer |
| `hover <x> <y>`, `click <x> <y>` | Moves the pointer, clicks |
| `js <statement>` | Runs JavaScript in the page |
| `expect <expression>` | Fails the scenario when the JavaScript expression is not true |
| `press <selector>`, `pull <x0> <y0> <x1> <y1> <seconds>` | macOS: a click on an element, a drag, as events of the system's mouse that the window routes |
| `print <expression>` | Writes its value on the standard output; `scanforge.frame()` gives the telemetry of the last image |

Lines that start with `#` are comments. A scenario that fails stops the program with status 1 and the number of its line.

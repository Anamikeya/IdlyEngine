# Milestone 7, slice 6: the shipped game's size, start-up and frame rate

The fresh Release build (`build-m7-windows-msvc-release`, built from an empty folder at `db8fcaa` and rebuilt at
`5277197`), 2026-11-07, by `Tests/Performance/milestone7_performance.ps1`. It packaged the sample with
`engine_editor --package` into a folder outside the repository and ran the packaged game with `--perf-run`, with nobody
at the controls and without the keyboard's focus. Each run waited for an idle desktop, and the desktop stayed idle
through every run. The machine is in `machine.txt`: a Ryzen 7 5800X with 128 GB and an RTX 3080, its display at
3840x2160 (Windows lists it at 59 Hz; the game's frames came at 60 a second). MB below is 2^20 bytes.

Three runs at `5277197`, one folder each (`5277197-1` to `5277197-3`):

| | Run 1 | Run 2 | Run 3 |
|---|---|---|---|
| The package | 17 files, 30.2 MB, zipped 20.9 MB | the same | the same |
| Start-up: the first frame after the program started, five starts | 787 to 812 ms | 786 to 807 ms | 777 to 817 ms |
| Vsync on, the game's own settings (1600x900, windowed): fps | 60.0 | 60.0 | 60.0 |
| frame p50, p99, the longest | 16.6, 34.0, 35.2 ms | 16.6, 18.6, 34.7 ms | 16.6, 18.6, 33.8 ms |
| CPU a frame, mean and p99 | 3.4, 6.9 ms | 3.4, 4.6 ms | 3.4, 4.5 ms |
| Vsync off: fps | 581 | 571 | 581 |
| frame p50, p99, the longest | 2.0, 4.1, 6.1 ms | 2.0, 4.3, 6.6 ms | 2.0, 4.2, 28.8 ms |
| CPU and GPU a frame, mean | 0.7 and 1.2 ms | 0.7 and 1.2 ms | 0.7 and 1.2 ms |

- **The package** (`package_files.txt` in each): the pack 22.2 MB, the program 6.7 MB, Visual Studio's four runtime DLLs
  1.0 MB, the nine materials 0.3 MB, the notices 32 KB. Every run made the same pack, byte for byte
  (`package_output.txt`: SHA-256 `bcc843be...a1ce1d`).
- **No frame took 100 ms or more** in any run. With vsync on, every run drew 3,599 frames in its minute. A frame now
  and then took two of the display's intervals rather than one: in runs 2 and 3, 1 in 100 or fewer took over 18.6 ms.
  In run 1, more did (its p99 34.0 ms). This session was busy through run 1, writing files, its window redrawing beside
  the game's, and quiet through runs 2 and 3.
- With vsync on, the GPU's timer includes waiting for the display, so its 14.8 to 14.9 ms is not work. With vsync off, a
  frame's GPU work is 1.2 ms. A tick of the game took 0.05 ms of gameplay, 0.06 ms of scripts and 0.02 ms of animation
  (`perf_vsync_on.txt`).
- **The first measurement, at `db8fcaa`** (`db8fcaa/`), before the two fixes of `5277197`, neither of which runs in a
  measured game: start-up 795 to 830 ms; vsync on 60.0 fps, p99 18.5 ms, the longest frame 21.4 ms; vsync off 574 fps,
  p99 4.4 ms, the longest 6.9 ms.

`summary.txt` in each folder is the script's summary; each `perf_*.txt` is the game's own `--perf-log`.

**The GPU tests at `5277197`:** `--smoke` (`gpu_release_smoke.txt`, `gpu_ci_smoke.txt`) and `--render-test`, 75 of 75
(`gpu_release_render.txt`, `gpu_ci_render.txt`), on both fresh builds.

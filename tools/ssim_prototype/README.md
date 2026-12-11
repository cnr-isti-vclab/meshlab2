# Standalone SSIM experiment

This experiment is independent of the MeshLab build. It reads a `QImage`, converts
it to 8-bit grayscale, wraps the pixels as a `cv::Mat` without copying them, and
computes a full-resolution SSIM map with OpenCV quality and rmgr::ssim. It does
not implement masks, float inputs, color management, or a MeshLab filter.

Install Qt 6 and OpenCV with the `quality` module, and obtain rmgr::ssim separately.
The measurements in the proposal used rmgr revision
`2ef5a2344ff0c7069d5c532ececd51997cdf4175` and both Homebrew OpenCV
5.1.0 and the pinned vcpkg `opencv4[core,quality]` 4.12.0#9 port.
Configure in a scratch directory:

```sh
cmake -S tools/ssim_prototype -B /tmp/ssim-experiment \
  -DCMAKE_BUILD_TYPE=Release -DRMGR_SSIM_ROOT=/path/to/ssim \
  -DOpenCV_DIR=/path/to/opencv/lib/cmake/opencv5
cmake --build /tmp/ssim-experiment
/tmp/ssim-experiment/ssim_prototype tests/sample_mesh/gargoyle_small/DSC_0039.JPG 1024 compare noise
```

Modes are `opencv`, `rmgr`, and `compare`; distortions are `noise`, `shift`, and
`identical`. Each invocation reads the same source, scales it to a square with Qt,
and applies the chosen deterministic distortion. Timing covers just the SSIM
call, with one thread and a map. The reported `peak_mib` is process peak RSS,
including Qt, OpenCV, input and output buffers. Compare library memory using
separate `opencv` and `rmgr` processes; `compare` keeps both maps and is for
output differences. For `compare`, `margin5` excludes the five-pixel border.
Each process performs one timed call, without a warm-up. Run multiple independent
processes and report the median. On Linux and macOS, RSS uses `getrusage`.

For the pinned vcpkg build, set `OpenCV_DIR` to the isolated installation's
`arm64-osx/share/opencv4` directory and add its `arm64-osx` installation root
to `CMAKE_PREFIX_PATH`. The measured port uses the standard static `arm64-osx`
triplet and builds both Debug and Release; the experiment uses Release.

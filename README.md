<div align="center">

<img src="assets/ISFLab-256.png" alt="ISFLab logo" width="128">

# ISFLab

### Your shaders, alive.

Browse, preview, edit and share [ISF](https://docs.isf.video/) shaders.<br>
Free and open source, for macOS, Windows and Linux.

</div>

<p align="center">
  <img src="docs/screenshot.png" alt="ISFLab showing the example shaders: media bin, parameters, live preview and GLSL editor" width="100%">
</p>

## Download

<div align="center">

<!-- release-downloads:start -->
**LATEST VERSION · [v0.4.6](https://github.com/PixelStereo/ISFLab/releases/tag/v0.4.6)**

[![macOS Apple Silicon](https://img.shields.io/badge/macOS-Apple_Silicon-6b7787?style=for-the-badge&logo=apple&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-macos-arm64-v0.4.6.zip)&nbsp;&nbsp;[![macOS Intel](https://img.shields.io/badge/macOS-Intel-515b69?style=for-the-badge&logo=apple&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-macos-x64-v0.4.6.zip)&nbsp;&nbsp;[![Windows Installer](https://img.shields.io/badge/Windows-Installer-2b6fb6?style=for-the-badge&logo=windows&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-windows-x64-v0.4.6-Setup.exe)&nbsp;&nbsp;[![Linux AppImage](https://img.shields.io/badge/Linux-Archive-b8821c?style=for-the-badge&logo=linux&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-linux-x64-v0.4.6.tar.gz)
<!-- release-downloads:end -->

</div>

## What you can do

| | |
|:--|:--|
| 🗂 **Browse** | Generators, filters and transitions, by name, type, category or your own tags. |
| 👀 **Preview** | Everything moves: filters on a test card, transitions between two pictures. Or use your own images and live feeds. |
| 🎚 **Edit** | GLSL beside a visual editor for inputs and passes. Keep your settings as the shader's defaults. |
| 📡 **Share** | Send the picture to Syphon, Spout, OMT, NDI® (from the next release) or a virtual webcam. |
| 📦 **Export** | A folder or a ZIP, with vertex shaders and images, ready to use elsewhere. |
| 🖼 **Recognise** | Shader thumbnails in your file browser, and Quick Look on macOS. |

## Get started

1. **Install.** On macOS, unzip and move ISFLab to Applications; it is not notarized by Apple, so you may have to allow it in *System Settings → Privacy & Security*. On Windows, run the installer. On Linux, unpack the archive.
2. **Open** **File → Load examples** to try a generator, a filter and a transition.
3. **Play** with the controls, then switch on an output in the **Output** menu.

[Video outputs and file-browser thumbnails](docs/guide.md): setup for each platform.

## Build from source

Needs **Qt 6.7+** (Widgets, Multimedia, Shader Tools and Qt's private headers), **CMake 3.21+** and a **C++17** compiler.

```sh
git clone --recurse-submodules https://github.com/PixelStereo/ISFLab.git
cd ISFLab
./build.sh
```

On Windows, run `build.cmd` from a Visual Studio developer shell. For live input on Linux, install the GStreamer development libraries and the shared-memory plugin. ISFLab renders with Metal on macOS, Direct3D 11 on Windows and OpenGL on Linux.

## License

[AGPL-3.0](LICENSE) · [Pixel Stereo](https://github.com/PixelStereo)

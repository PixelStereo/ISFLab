<div align="center">

<img src="assets/ISFLab-256.png" alt="ISFLab logo" width="112">

# ISFLab

### Your shaders, alive.

**Browse, preview, tweak and share ISF shaders.**<br>
For macOS, Windows and Linux. Free and open source, by Pixel Stereo.

- **Browse** generators, filters and transitions by name, type or category, and make your own collections with tags (right-click a shader, Tags).
- **Preview** filters with an animated test card and transitions with looping **BEFORE / AFTER** cards. Use your own images, ISF generators or live feeds via Syphon, Spout, NDI®, OMT or GStreamer shared memory.
- **Share** the preview with other software from the **Output** menu: Syphon (macOS), Spout (Windows), a virtual webcam through v4l2loopback (Linux), or NDI® or OMT over the network (macOS, Windows, Linux, Raspberry Pi). See [Video outputs](#video-outputs).
- **Edit** GLSL alongside a visual editor for inputs and passes. Save your preview settings as shader defaults.
- **Export** filtered shaders to a folder or ZIP with their vertex shaders, images and relative paths intact.

## Download

<!-- release-downloads:start -->
**LATEST VERSION · [v0.4.6](https://github.com/PixelStereo/ISFLab/releases/tag/v0.4.6)**

[![macOS Apple Silicon](https://img.shields.io/badge/macOS-Apple_Silicon-6b7787?style=for-the-badge&logo=apple&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-macos-arm64-v0.4.6.zip)&nbsp;&nbsp;[![macOS Intel](https://img.shields.io/badge/macOS-Intel-515b69?style=for-the-badge&logo=apple&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-macos-x64-v0.4.6.zip)&nbsp;&nbsp;[![Windows Installer](https://img.shields.io/badge/Windows-Installer-2b6fb6?style=for-the-badge&logo=windows&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-windows-x64-v0.4.6-Setup.exe)&nbsp;&nbsp;[![Linux AppImage](https://img.shields.io/badge/Linux-Archive-b8821c?style=for-the-badge&logo=linux&logoColor=white&labelColor=1a1c20)](https://github.com/PixelStereo/ISFLab/releases/download/v0.4.6/ISFLab-linux-x64-v0.4.6.tar.gz)
<!-- release-downloads:end -->

## See it move before you use it

A folder of shaders is just a list of file names. ISFLab turns it into something you can play with.

- **🗂 Find the right one.** Browse generators, filters and transitions by name, type or category, and build your own collections with tags (right-click a shader, **Tags**).
- **👀 Judge it at a glance.** Filters run on an animated test card, transitions loop between **BEFORE** and **AFTER** cards. Or feed them your own images, ISF generators, or live pictures through Syphon, Spout or GStreamer shared memory.
- **🎚 Make it yours.** Edit the GLSL beside a visual editor for inputs and passes, then save your settings as the shader's defaults.
- **📡 Send it anywhere.** Syphon, Spout, a virtual webcam or OMT over the network.
- **📦 Take it with you.** Export filtered shaders to a folder or a ZIP, with vertex shaders, images and relative paths intact.
- **🖼 See shaders in your file browser.** Thumbnails in Finder, Explorer and Linux file managers, plus Quick Look on macOS.

Build with **Qt 6.7+** (Widgets, Multimedia and Shader Tools, with Qt's private headers), **CMake 3.21+** and a **C++17** compiler.

ISFLab renders with Metal on macOS, Direct3D 11 on Windows and OpenGL on Linux, through Qt's QRhi. Shaders are translated to each at run time.

## Install

- **macOS** (Apple Silicon and Intel): unzip and move ISFLab to Applications. The app is not notarized by Apple: the first time, you may have to allow it in *System Settings → Privacy & Security*.
- **Windows x64**: run the installer, which bundles the runtime libraries and adds ISFLab to the Start menu.
- **Linux x64**: unpack the archive.

## Video outputs

The rendered picture can be shared with other software. Every output is off until you enable it in the **Output** menu, and costs nothing while it is off. The picture is shared at its render size: choose a fixed resolution in the preview for a stable size. Nothing is sent while the preview is paused or hidden.

| Output | Platform | How it works |
| --- | --- | --- |
| **Syphon** | macOS | The GPU texture is shared (a GPU-side copy, no read-back). |
| **Spout** | Windows | The GPU texture is shared (a GPU-side copy, no read-back). |
| **Virtual webcam** | Linux, Raspberry Pi | The picture is read back, converted to YUYV and written to a v4l2loopback device. Needs the module: `sudo modprobe v4l2loopback exclusive_caps=1 card_label=ISFLab` (`exclusive_caps=1` makes it visible to Chrome). The size cannot change while another application has the camera open. |
| **NDI®** | macOS, Windows, Linux, Raspberry Pi | The picture is read back and sent over the network. The NDI runtime is not included: install it ([NDI Tools or the NDI Redistributable](https://ndi.video)). NDI® is a registered trademark of Vizrt NDI AB. |
| **OMT** | macOS, Windows, Linux, Raspberry Pi | The picture is read back and sent over the network ([Open Media Transport](https://github.com/openmediatransport), MIT license; the VMX codec runs on the CPU). `libomt` and `libvmx` are included in the downloads (built from source by the release workflow). When you build ISFLab yourself, run `python3 third_party/pxs-av/scripts/build_omt.py out` (needs the .NET 8 SDK and clang) and put them next to the application, in `OMT_LIBRARY_DIR` or in the system's library folder. On Linux it also needs the Avahi service. |

The read-back is asynchronous (each picture arrives a few frames later), allocated only while a read-back output is on and only again when the picture's size changes. Conversion and sending run in a thread of their own; a late output drops pictures instead of slowing the preview.

Each output can be left out of the build with `-DISFLAB_OUTPUT_SYPHON=OFF`, `-DISFLAB_OUTPUT_SPOUT=OFF`, `-DISFLAB_OUTPUT_V4L2=OFF`, `-DISFLAB_OUTPUT_OMT=OFF` or `-DISFLAB_OUTPUT_NDI=OFF` (the last two also remove the NDI and OMT sources). Preferences holds the output name, the virtual webcam device and the OMT quality.

## Shader thumbnails in the file browser

ISFLab shows ISF shaders (`.fs`, `.isf`) as a frame of themselves in the file browser, rendered like its preview: filters on the test card, transitions halfway, generators a moment after they start. A shader that does not render gets a card with its name and type; a `.fs` file without the ISF header keeps its usual icon.

| Platform | What you get | Setup |
| --- | --- | --- |
| **macOS** | Finder icons and the space-bar Quick Look preview (with the description, credit, categories and inputs) | Move ISFLab to Applications and open it once. If Finder still shows text icons, log out and back in: Quick Look keeps the extension it chose for a file type. The extensions are listed in System Settings → General → Login Items & Extensions → Quick Look. |
| **Windows** | Explorer thumbnails | Open ISFLab once: it registers the thumbnails for your account. |
| **Linux** | Thumbnails in file managers that use thumbnailers (Nautilus, Nemo, Caja, Thunar with Tumbler) | Installed with ISFLab (`cmake --install`). From the archive, see below. |

From the Linux archive, in its folder:

```sh
mkdir -p ~/.local/share/thumbnailers ~/.local/share/mime/packages
sed "s|isflab-thumbnail|$PWD/bin/isflab-thumbnail|g" share/thumbnailers/studio.pixelstereo.isflab.thumbnailer > ~/.local/share/thumbnailers/studio.pixelstereo.isflab.thumbnailer
cp share/mime/packages/studio.pixelstereo.isflab.xml ~/.local/share/mime/packages/
update-mime-database ~/.local/share/mime
```

Nautilus runs thumbnailers in a sandbox that only sees `/usr`: for it, install ISFLab under `/usr`. KDE's Dolphin uses its own thumbnail plugins and does not show them.

`isflab-thumbnail <shader> <output.png> [size]` writes the same picture from the command line.

## Build from source

Clone with `git clone --recurse-submodules https://github.com/PixelStereo/ISFLab.git`.

Build with **Qt 6.5+** (Widgets, OpenGL, OpenGL Widgets and Multimedia), **CMake 3.21+** and a **C++17** compiler.

```sh
./build.sh
```

On Windows, run `build.cmd` from a Visual Studio developer shell with Qt on CMake’s search path. For live input on Linux, build with the GStreamer development libraries and install the shared-memory plugin.

Push a version tag such as `v0.0.1` to publish macOS, Windows and Linux builds through GitHub Actions.

[ISF documentation](https://docs.isf.video/)

## License

AGPL-3.0, see [LICENSE](LICENSE).


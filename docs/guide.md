# ISFLab guide

[← Back to the README](../README.md)

## Video outputs

The rendered picture can be shared with other software. Every output is off until you enable it in the **Output** menu, and costs nothing while it is off. The picture is shared at its render size: choose a fixed resolution in the preview for a stable size. Nothing is sent while the preview is paused or hidden.

| Output | Platform | How it works |
| --- | --- | --- |
| **Syphon** | macOS | The GPU texture is shared (a GPU-side copy, no read-back). |
| **Spout** | Windows | The GPU texture is shared (a GPU-side copy, no read-back). |
| **Virtual webcam** | Linux, Raspberry Pi | The picture is read back, converted to YUYV and written to a v4l2loopback device. Needs the module: `sudo modprobe v4l2loopback exclusive_caps=1 card_label=ISFLab` (`exclusive_caps=1` makes it visible to Chrome). The size cannot change while another application has the camera open. |
| **NDI®** | macOS, Windows, Linux, Raspberry Pi | The picture is read back and sent over the network. Not in v0.4.6: it arrives with the next release. The NDI runtime is not included: install it ([NDI Tools or the NDI Redistributable](https://ndi.video)). NDI® is a registered trademark of Vizrt NDI AB. |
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

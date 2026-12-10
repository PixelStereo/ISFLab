Video shared with other applications (Syphon, Spout, NDI, OMT) goes through [pxs-av](https://github.com/PixelStereo/pxs-av) (`pxs-av/`, AGPL-3.0), which builds [Syphon](https://github.com/Syphon/Syphon-Framework) (`pxs-av/third_party/syphon/License.txt`) and [Spout2](https://github.com/leadedge/Spout2) (`pxs-av/third_party/spout2/LICENSE`) from its own pinned submodules.


OMT (Open Media Transport, [libomt and libvmx](https://github.com/openmediatransport), MIT license) is not built with ISFLab: pxs-av loads the libraries at run time, when they are installed next to the application or in the system's library folder. The virtual webcam output uses the Linux kernel's V4L2 interface (`linux/videodev2.h`) and the v4l2loopback module, both GPL-licensed and neither linked nor shipped.

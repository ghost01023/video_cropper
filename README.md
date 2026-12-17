# The Brief
A video cropper that runs on *QML* and uses the *libmpv* library to allow video traversal (frame and timing based) and marking individual frames in a collection called a **Bar**. All the keyed frames in a bar are then interpolated linearly to generate intermediate keyframes. This reduces the time and effort it would take to sync each keyframe by hand.

## Requirements
`video-cropper` requires these libraries to be installed and setup on your system.
 1. [*ffmpeg*](https://github.com/ffmpeg/ffmpeg)
 2. [*QT 6 and dependencies*](https://github.com/qt/qt5) - `qt6-base`, `qt6-declarative`, `qt6-wayland` (*optional for Wayland*)
 3. [*mpv*](https://github.com/mpv-player/mpv)

## Building the app
Make sure `cmake` is installed on your system.
```
git clone https://github.com/ghost01023/video-cropper.git
cd video-cropper
mkdir build && cd build
cmake .. && cd .. && cmake --build build
./build/video_cropper
```


## Usage
*VideoCropper* emphasizes Vim motions to allow rapid resizing and placement of key-frames on the video. The *shortcuts* are shown in the app's overlay. For completeness' sake, they are written down here.
**Note**: Arrow keys can be used in place of `h`|`j`|`k`|`l` should the user feel more comfortable with those. I understand not everyone wants to waste their life learning Vim.
The app - just like Vim - has works in modes and the same shortcuts work differently in different modes.
There are currently three modes:
	**Video Mode** which allows video traversal
| VideoMode Key				| Effect														|
|---|--|
|`[0-9]*g`          	|Go to given frame: 								|
|`[0-9]*h`          	|Seek *back* this many seconds			|
|`[0-9]*l`						|Seek *forward* this many seconds		|
|`h`/`l`							|Seek *back*/*forward* 5 seconds		|
|`<Shift>[h`/`l]`			|Seek *back*/*forward* 10 seconds		|
|`<Ctrl>[h/l]`				|Seek *back*/*forward* 60 seconds 	|


**Key-Frame Mode** which is used to place and modify Key-Frames

|**KeyFrame Mode Key**		| Effect												|
|---|--|
|**<**`Ctrl`**>** + **[**`h`\|`j`\|`k`\|`l`**]** | Select deselect one of four sides of key-frame for tuning|
|**[**`h`/`j`/`k`/`l`**]** | If a key-frame side is **selected**, move it *one pixel* in the desired direction. Same axis constraint |
|**<**`Shift`**>** + **[**`h`\|`j`\|`k`\|`l`**]** | If a key-frame side is **selected**, move it *five pixels* in the desired direction. Same-axis constraint|
|**[**`h`\|`j`\|`k`\|`l`**]**| If a key-frame is **not selected**, move the entire key-frame one pixel in the desired direction|
|**<**`Shift`**>** + **[**`h`\|`j`\|`k`\|`l`**]** | If a key-frame is **not selected**, move the entire key-frame *5 pixels*|
|`i`											| Place key-frame (starting a **Bar**)|
|`e`											| End placement (interpolation happens b/w last placed key-frame and this one. `i`-`e` creates a complete **Bar** |
|`.` (Period)							| Jump ahead *1`frame*|
|`,` (Comma)							| Jump back *1 frame*|
|`-` (Minus)							| Removes a placed key-frame at current position. No effect if key-frame not placed|

**Timeline Mode** used to browse complete placed **Bars**
A **Bar** is a continuous grouping of Frame A and Frame Z where A != Z and any number of frames (keyed or non-keyed) exist. As soon as a frame is placed via `i`, whenever an operation is performed on the following frames, they are treated as mid-key-frames until final frame is signaled by pressing `e`.
|**Timeline Mode Key**		| Effect													|
|---|--|
|**[**`h`\|`l`**]**				| Cycle between Bars linearly			|
|`dd`											| Erase the selected Bar					|
|`o`											| Loop playback endlessly through current bar	|
|`O`											| Loop playback endlessly through placed bars (exclude non-bar sections of the timeline)	|

**General keys**
|Key|Effect|
|---|--|
|`space`									| Play/Pause the video										|
|**<**`Ctrl`**>** + `B`		| Switch in and out of the Timeline view	|
|`~` (tilde)							| Show shortcut overlay 									|


## Small Note
This is a prototype branch. Some features written about in the README may not be present here right now.


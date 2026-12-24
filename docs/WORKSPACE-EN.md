# Trichrome Lab 0.6 · Workspace and three-shot RGB grouping

[中文](../STUDIO-0.5-ZH.md) · [RGB light calibration](LIGHT-CALIBRATION-EN.md) · [Home](../README.md)

The Studio workspace is shared by Windows and macOS. Trichrome Lab reads your originals without changing them. It does not automatically invert negatives or remove the film base. You do not need Adobe DNG Converter or another color grading application.

[Import and grouping](#import-and-grouping) · [Workspace](#workspace) · [Light calibration](#light-calibration) · [Color calibration](#color-calibration) · [Input profiles](#external-input-profiles) · [Batch export](#batch-export) · [Output formats](#output-formats)

## Import and grouping

On Windows, run the [installer](../README.md). If you have an extracted application folder, keep **Trichrome Lab.exe** with its runtime files. On Apple silicon, open the complete **Trichrome Lab.app**. Quit the older version before upgrading because both versions share a job database. See the [Mac build and verification notes (Chinese)](MACOS14_BUILD_ZH.md).

Choose **Capture mode** before importing. Use **Add files…**, **Add folder…**, or drop files onto the preview. Folder import reads only the selected folder, not its subfolders. To change modes, clear the filmstrip first. **Clear** does not delete originals or exports.

| How you photographed one frame | Capture mode | Files per frame |
| --- | --- | --- |
| One color exposure under white light | **Single RAW · White** | 1 |
| One color exposure with all three RGB lights on | **Single RAW · Mixed RGB** | 1 |
| Separate red, green and blue exposures | **Trichrome · R + G + B** | 3 |

**Single RAW** uses the mode you chose, not a filename suffix. Names containing W, RGB, R, G, B or any other text are fine. This also applies to tethered imports. If a folder contains both lighting setups, import them in separate batches with the matching presets. A single monochrome exposure cannot produce a color image.

### Grouping three exposures into one frame

Only three-shot capture requires grouping. These are the rules for scanning film, not the order for calibrating a monochrome camera.

1. **With channel labels:** R, G and B markers take priority. For example, `FUJI200_10_3_R`, `FUJI200_10_4_G` and `FUJI200_10_5_B` belong to one frame. Give each group a unique shared prefix.
2. **Without labels:** the default **By capture time** reads the camera's EXIF timestamps, including milliseconds when available. It sorts shots from earliest to latest, then takes three at a time in **R → G → B** order. Ties use natural filename order. If the batch lacks complete capture times, the app uses natural filename order for the batch.
3. **Other ordering options:** before importing, choose **Group by filename** or **By modification time**. The latter uses the file system's modification time, not the camera's capture time.

If a number is missing within a group or consecutive shots are more than **30 seconds** apart, the default grouping pauses to avoid using a shot from the next frame. Completed groups remain intact. Add the missing shots to continue. For intentional long exposures, verify the sequence, clear the filmstrip, then choose **Group by filename** and import again. When times and sequence numbers are unreliable, check that the first shot is red and that every frame has three exposures. The app cannot detect every missing shot.

## Workspace

The left sidebar contains **Calibration** (CCM, ICC and DCP input profiles) and **Lens** (lens corrections and custom flat fields). Below the histogram on the right, switch between **Output** and **Recipes**. Under **Output → Files & naming**, choose a folder and filename suffix. The export buttons remain available on either tab. Use the arrows along the edges to collapse the left sidebar, filmstrip and right sidebar independently.

### Navigate and select frames

- Click a thumbnail to view that frame. Its highlighted outline marks the **current frame**. The check mark means **selected for export**. These are independent. Wait for preview processing to finish before judging color.
- Use the thumbnail check box, Ctrl-click (Command-click on Mac) to toggle a selection, or Shift-click for a range. **All** and **None** change the selection. Filter by **All**, **Selected**, **Errors** or **Done** to change which thumbnails you see.
- Above the filmstrip, the filename, arrows and position counter follow the active filter. The selection count beside **All** counts *every* checked frame. Navigation wraps to two lines in narrow windows and still works with the filmstrip collapsed. Hover for file paths and status.
- **Close image** (Ctrl+W on Windows or ⌘W on Mac) removes the current frame or three-shot group from the workspace without deleting files. You will see the next matching frame, the previous one if there is no next frame, or all frames if none match. Close the last frame to start a new import. Stop watching and finish queued jobs before removing frames. On Mac, ⌘W closes the window when no frame is open.

### Inspect the preview

**Before**, **Split** and **After** change the display only. **Before** keeps the same optical corrections but omits CCM, ICC and DCP color processing. It does not send raw sensor values directly to the screen. Drag the divider in **Split**; in other modes, drag to pan. Scroll to zoom. **1:1** refers to pixels in the preview cache, not full-resolution RAW pixels. The sRGB preview does not replace soft proofing in your destination application.

**Calibrate light** and **Device control** are at the right of the title bar. Labels shorten in narrow windows. The lower right shows the queue, **Pause** / **Resume**, language options and **About** next to **English**. In small windows or when the right sidebar is closed, **Recipes** also appears in the bottom bar.

The three swatches at the bottom left are **Charcoal**, **Gray** and **Stone**, from left to right. **Stone** is the default for new users and replaces the previous light gray setting. The checked swatch is active. Changes take effect immediately and persist across launches. They affect only the interface, never the image, export or recipe.

### Tethered import

Click **Tether folder** and choose the destination folder in your camera software. Watching starts immediately. Click again to change folders; canceling leaves the current folder active. To include files already there, click **Stop watching**, turn on **Include existing files**, then click **Start watching**.

By default, Lab checks every two seconds. It examines a file's header after size and modification time are stable for two consecutive scans. It remembers processed files across launches. Reimport earlier files manually if needed. Use separate folders for input and output. If your capture or sync software pauses during writes, have it write under a temporary extension and rename the file when complete.

## Light calibration

Open **Calibrate light**. For detailed instructions, see [RGB light calibration](LIGHT-CALIBRATION-EN.md).

| Camera | Blank light panel | Developed, unexposed film base from the same roll |
| --- | --- | --- |
| Color, including cameras set to a monochrome picture style | One mixed RGB RAW | One mixed RGB RAW |
| True monochrome | Separate shots: G → R → B | Separate shots: B → G → R |

1. **Set up.** For a color camera, turn on all three lights and take one MIX RAW per calibration round even if you plan to scan with three exposures. Switch to manual focus if autofocus cannot lock on the blank panel. A roll ID is optional for color calibration.
2. **Set the camera.** Use manual exposure and RAW. Turn off Auto ISO. Use the sharpest aperture for your lens (typically f/4–f/8) and the lowest native ISO, such as 64, 80 or 100. Keep color cameras at **5500 K** during calibration. Lab reads RGB AIR levels when the device is idle. For RGB PRO, adjust the panel manually and enter the actual values. Import manually or select a tether folder.
3. **Sample.** No selection is needed for a blank panel. For film base, select an unexposed area from the same roll, away from sprocket holes, edge lettering and images. The eyedropper averages an 8 × 8 area of the original pixels inside the selection. Monochrome capture also supports three single-channel TIFFs. Check their channel assignments and shooting order.
4. **Balance the channels.** Color MIX peaks and the preview use the RAW's as-shot white balance gains. Clipping is measured on the original sensor signal. Once exposure is usable, keep shutter speed, aperture and ISO fixed and adjust the lights. When exposure, uniformity and channel checks pass and all three readings are within ±2 of the rounded midpoint of the highest and lowest values, you can finish. For example, **120 / 121 / 123** is acceptable. There is no fixed brightness target.
5. **Finish & save.** A name is optional. Saving creates a calibration record and a lamp preset and stops automatic reception. With a color camera, photograph the blank panel and set a custom white balance after panel alignment. After film-base alignment, keep **5500 K** instead. With a monochrome camera, saving completes calibration.
6. **Scan the film.** Adjust exposure with shutter speed only. Keep the aperture, ISO and light levels fixed.

For true monochrome or older per-light sessions, software balancing for three-shot work requires an independent verification set and your confirmation before application. It cannot be combined with CCM. Native output bypasses both. Confirm again if the physical setup changes.

## Color calibration

To use a saved preset, select the matching calibration under **Calibration**. To create one:

1. Click **Calibrate…** and **Load reference…**. Use the IT8 XYZ data for your own numbered target.
2. Click **Load target…** and, optionally, **Load flat…** or **Load flats…**. For single-shot work, use one target and one matching flat. For three-shot work, use three of each.
3. Set the orientation and align all four corners. Click **Analyze chart**, review the result, then **Save preset…**.

Use an unobstructed blank panel under the same light, with the same camera position and aperture, for a measured flat. A faster shutter speed is fine to avoid clipping. Choose whether to apply the measured flat only to the target or also to film. When applied to film, it replaces vignette correction to avoid compensating twice. Automatic flat-field estimation applies to the target only and is skipped if the estimate is unreliable.

Standard calibration uses a white-point-constrained 3 × 3 matrix. High-precision negative mode retains the standard matrix's luminance (Y); slide mode can also fit lightness. A fitted ΔE value is not a measurement of color error on another batch of film.

Recalibrate after changing the camera, lens, reproduction ratio, light spectrum or channel ratios. Lab checks recorded camera, lens, ISO, aperture, exposure and dimensions, but cannot infer LED ratios from RAW data.

## External input profiles

Under **Calibration → Input profile**, choose **Load ICC** or **Load DCP**, or drop a single profile onto the preview. Stop watching the tether folder before loading a profile. Use one color method at a time: ICC, DCP, CCM or three-shot light balancing. You can still apply a compatible measured flat and lens corrections.

- **ICC / ICM:** Choose an RGB input profile made for your capture setup and its native RGB values. Monitor profiles are generally unsuitable.
- **Single-shot DCP:** The profile must match the camera model.
- **Three-shot DCP:** Use a profile made for your three-shot `RGB-v1` setup, not the camera's single-shot profile. Export the chart with **DNG · DCP profiling**, then build the DCP in profiling software.

Each profile is limited to 32 MiB. **Disable** bypasses the loaded profile. **Enable** restores it. **×** removes the current selection without changing queued jobs or saved recipes.

## Batch export

1. Open any frame. Set the CCM, DCP or ICC profile, lens corrections and independent flat field.
2. Check the frames to include. The frame you used to set up the batch does not have to be checked.
3. Click **Export selected**. All checked frames use a snapshot of those settings taken when they enter the queue. Later changes do not affect queued jobs.

**Current** exports the current frame; **Export all** exports the entire filmstrip. Filters change visibility only. **All** and **Export all** still cover the full filmstrip. With **Auto-export on import** off, preview before exporting manually. With it on, manual and tethered imports both enter the queue automatically.

An exact automatic lens match takes priority. A manually selected lens carries over only to frames with matching camera and lens information. Flat-field compatibility checks and output-specific bypass rules still apply.

### Recipes and filenames

Save a recipe from **Recipes** in the sidebar or bottom bar. Recipes include capture mode, input profile, CCM path, lens strategy, color space, encoding curve, headroom, compression, naming and output folder. Choose a recipe by name to apply it, save under the same name to update it, or use **×** to remove it. Recipes do not change hardware settings. On another computer, import your calibrations first and update the local paths.

By default, exports go to the `RGB` subfolder beside the originals. Name conflicts receive a number; existing exports are not overwritten.

### Pause and resume

**Pause** takes effect after the current job. If you confirm closing while exporting, Lab finishes writing the current result and saves the remaining queue. At the next launch, check the folders and click **Resume**. Restart folder watching manually. Failed jobs can be retried with the current settings.

The queue is not a complete project archive. Reimport completed frames and manual previews that were never queued. After a power interruption, check the output folder before resuming: a file may already have been written before the job status was saved, causing a numbered duplicate. Do not run multiple instances against the same job database.

## Output formats

| Format | What happens to the image |
| --- | --- |
| Single or three-shot **TIFF · Output ICC** | Native linear data → optional measured flat → optional vignetting, distortion and lateral chromatic aberration corrections → color transform → linear Rec.2020 → fixed headroom → target color space and curve → 16-bit integer TIFF with embedded output ICC. ZIP compression is optional. |
| Three-shot **DNG · Rendered** | Uses the color transform and selected calibration and lens settings. The rendered DNG is not a camera-original CFA file. |
| Three-shot **TIFF · Native (no ICC)** | Native linear data without an ICC profile, CCM, flat field, lens corrections, output color space conversion or gamma encoding. |
| Three-shot **DNG · DCP profiling** | Native three-channel DNG using the bundled Adobe SDK's default profiling parameters. |
| Three-shot **DNG · Embed DCP** | Available when the active DCP permits embedding. Preserves native linear pixels with the profile and skips flat-field and lens corrections. |

With CCM enabled, single-shot conversion uses the measured matrix or RPCC. Without input calibration, it uses the camera RGB matrix and as-shot white balance, falling back to pre-multipliers if necessary. Gains are normalized to the maximum to preserve highlights. Uncalibrated three-shot output assumes linear sRGB. Calibrated and uncalibrated paths have different white-point and brightness references, so brightness can change.

Image orientation follows sensor coordinates. Rotating or flipping the chart during calibration maps the patches; it does not automatically flip the film.

### Color space, curve and exposure

- **Color space and encoding are independent.** Choose the primaries and white point (sRGB, P3, Adobe RGB, Rec.2020, ProPhoto or AP1), then choose linear 1.0, a pure power curve (1.8, 2.2, 2.4 or 2.6) or the piecewise sRGB curve. Nonlinear AP1 is not standard ACEScg. ProPhoto primaries with a pure 1.8 curve do not reproduce the toe of the standard ROMM curve. The output ICC describes your actual combination. Open the result in an ICC-aware application.
- **TIFF headroom** lowers exposure by 0, 0.5, 1, 2 or 3 EV before writing. The preview's `<0` and `>1` estimates count pixels with any channel outside the target linear RGB range, including borders and perforations. Values are clipped when written as integers. Hover over the thumbnail for full-size statistics.
- **RAW saturation** is a separate sensor-level check at export. Hover over a thumbnail to review warnings. Lab no longer creates `.raw-quality.json` files in the output folder. Removing an older report does not affect the image.
- **TIFF metadata** includes available make, camera model, capture time, shutter speed, aperture, ISO, focal length and lens model. Three-shot exports use the G exposure. Full MakerNotes, original CFA data and GPS are not copied.

### Lens matching and performance

New workspaces use automatic identification. Lab checks the bundled Lensfun data against camera model, mount, crop factor, lens and measurement conditions. You can substitute an exact database lens name for the EXIF name. Supported rectilinear models are `ptlens`, `poly3` and `poly5` for distortion, `linear` and `poly3` for lateral chromatic aberration, and `pa` for vignetting. Tolerances are 0.5 mm in focal length and 0.1 in aperture. Otherwise equivalent records use the nearest measured distance.

Ambiguous matches, missing records and unsupported models can be skipped. The preview lists the corrections actually applied. This is not the full Lensfun engine. It does not support Adobe LCP, user-defined lens models, magnification interpolation, fisheye correction or longitudinal chromatic aberration. Your macro working distance may differ from the database measurements. Prefer a flat measured on your own setup and verify geometry and lateral color using a grid, not just the detected model name.

Preview and full-resolution export use the same transform order but decode at different resolutions. Calibration fitting uses sensor coordinates and the selected flat field, without geometric correction of the sample boxes. Turn off vignette correction when checking exposure consistency.

For high-resolution files, use a local SSD and leave memory available. A 9566 × 6374 uncompressed TIFF takes about 366 MB. One preview and one export job can run at a time; decoding and transforms may use multiple threads.

## Reference notes

See [Source attribution](../SOURCE_ATTRIBUTION.md) and [Third-party notices](../THIRD_PARTY_NOTICES.md) for project and dependency details. If older instructions use different names or locations for controls, follow the 0.6 guide above.

<details>
<summary>Earlier versions and interface changes</summary>

### 0.5-test.10.1 — External input profiles

1. Choose three-shot or single-shot capture and import the RAW files. Drag them in or use the file and folder buttons on the empty canvas. In this version, wide windows also let you add files from the filmstrip. In smaller windows or with the filmstrip collapsed, the buttons were in the left sidebar.
2. On the left, open **Calibration**. Under **Input profile**, just below **Color calibration · CCM**, choose **Load ICC** or **Load DCP**. Alternatively, drag a single profile onto the preview. If a tether folder is active, click **Stop watching** first.
3. Once loaded, the profile name and status appear. Check the result with **Before**, **Split** and **After**. **Disable** temporarily bypasses the profile without removing it; **Enable** restores it. **×** removes only the current selection. Saved recipes and queued jobs retain their own copies.
4. If loading fails or the DCP does not match the current frame's camera model, the existing calibration stays in place. If you load a profile before importing RAW files, Lab checks each frame again on import and refuses to export mismatched frames.
5. Choose one color calibration method: ICC, DCP, CCM or three-shot light balancing. Enabling one disables the others. External profiles can be combined with an independent flat field and lens corrections. Save your existing recipe before changing capture or sensor mode, then reselect the profile.

| File | Requirements and use |
| --- | --- |
| RGB ICC or ICM | Use an input profile matching the capture conditions and native RGB values, up to 32 MiB. Valid camera, scanner and RGB color-space profiles are supported. LittleCMS applies the profile's curves, matrices or lookup tables directly to native RGB values. Nonlinear curves change brightness. Display profiles are generally unsuitable for calibrating captures. |
| Single-shot DCP | Use an RGB DCP restricted to a camera model, up to 32 MiB. The profile must match the RAW file's model or make and model. Lab uses camera white balance information when available. |
| Three-shot DCP | Use a profile made for the specific three-shot setup, identified as `RGB-v1`. Export a composite color chart with **DNG · DCP profiling**, then create the DCP in profiling software. The original camera's single-shot DCP is not a substitute. |

White-light and mixed RGB single shots always export as 16-bit TIFF. Three-shot composites also support DNG and native linear TIFF. With an ICC or DCP active, the right sidebar shows **Input profile** and its status.

**TIFF · Output ICC** and **DNG · Rendered** convert the input-calibrated result to linear Rec. 2020 before output. For TIFF, choose the output color space and encoding curve separately on the right. Lab embeds the corresponding output ICC profile. Native linear TIFF and DCP profiling DNG bypass input calibration. When a three-shot DCP allows embedding, **DNG · Embed DCP** also appears. This preserves native linear pixels and the profile, skipping flat-field and lens corrections. A DNG viewer's default curve may differ from the workspace preview.

Lab validates each input profile and stores a copy by SHA-256 digest under `input-profiles/` in the application data directory. Moving or replacing the original does not affect existing recipes or jobs. If a stored copy is missing or invalid, Lab reports an error for the frame. Reload your profiles when moving to another computer.

### 0.5-test.10 — Interface refinements and filmstrip navigation

- This version kept the 0.5-test.9 layout and reused the line icons and filtered navigation from 0.5-test.7 without bringing back the old sidebars. Vector icons were added to both tool panels, the histogram, filmstrip and top bar. **Before**, **Split** and **After** became a segmented control in the same place. The thumbnail outline marked the current frame; a check mark selected it for export.
- In `StudioTitleBar.qml` and `StudioWindow.qml`, the arrows to the right of the filename navigated the active filter. The counter showed position / matching frames. If the filter excluded the current frame, the position read **—**; either arrow could still jump to a matching frame. Navigation worked with the filmstrip collapsed and left export selections unchanged. The bottom counter still showed selected / total frames.
- `Theme.qml`, `ControlSurface.qml`, `StudioIcon.qml`, `ThemedButton.qml` and `ThemedComboBox.qml` adopted consistent R4 vector outlines. In `studio_title_bar_win.hpp`, restored windows had a two-logical-pixel corner radius, recalculated on scaling and removed when maximized. Image processing, CCM calculations, device protocols and file formats were unchanged.

#### Mac integration and verification

1. The Windows branch `feature/studio-finish-0510` was based on `feature/unified-titlebar-059`. The Mac integration branch `feature/mac-compat-0510` included the Apple silicon changes from test.6. Build from the full source in a separate directory as described in [Developing on macOS](#developing-on-macos).
2. This release used QtQuick.Shapes and PathRectangle. Check the QtQuick/Shapes plugin and related frameworks when packaging. Keep AppKit's native corners and traffic-light buttons on Mac. The R2 window region and clipping code were Windows-only. Test Retina, full screen, resizing, long filenames, both interface languages and top-bar button clicks on Mac hardware.
3. Retain the `titlebar`, `layout`, `compact`, `chartview` and `lightguide` checks. The new `filmnav` test used `FUJI200_10_1_W.ARW`, `FUJI200_11_1_W.ARW` and `FUJI200_12_1_W.ARW` to verify **01 / 03**, previous/next navigation, the selected-only filter and preserved check marks. It neither connected to a light panel nor exported images. Without real captures, use the synthetic tests in the Mac build guide.

### 0.5-test.9 — Unified title bar

- This release retained the independent flat field and two-sidebar layout from 0.5-test.8. Only the main window combined the system title bar and toolbar. It kept the large icon, branding and centered filename; hovering revealed the full path. Image processing, color management, file formats, device communication and calibration windows were unchanged.
- Windows placed minimize, maximize/restore and close at the top right. Dragging the bar moved the window; double-clicking toggled its size. Resize borders scaled with DPI. Maximizing used the current monitor's work area. The close button and Alt+F4 followed the same confirmation flow. The taskbar and window switcher retained the app name and icon.
- Layout and interaction lived in `qml/StudioTitleBar.qml` and `qml/StudioWindow.qml`. Only the main window used the platform integration in `src/main.cpp`. Native Windows borders and work areas were handled in `src/studio_title_bar_win.hpp`, macOS windows in `src/native_open_panel.mm` and its header. CMake registered the components and linked comctl32 on Windows and AppKit on Mac. Both packaging scripts were updated.

#### Mac integration and verification

1. The source branch `feature/unified-titlebar-059` was based on `feature/independent-flatfield-058`. The original integration procedure was to save local work, run `git fetch origin`, then create a local verification branch with `git switch -c mac/titlebar-059 origin/feature/unified-titlebar-059`. Review and merge any separate Mac changes on your own integration branch. Reconfigure as in [Developing on macOS](#developing-on-macos) rather than copying only QML.
2. Retain standard AppKit windows and the three upper-left controls. Content extends under the transparent title bar, leaving room for the buttons in the main toolbar. Do not apply Windows frameless flags on Mac. The original Qt 6.8 configuration remained compatible. On newer Qt versions exposing `topPadding`, the main window set it to zero to avoid double padding.
3. Windows checks cannot replace physical Mac tests. Check Retina and external screens, clicks in both upper corners, entering and exiting full screen, dragging, double-clicking, long filenames, both languages and canceling close with unfinished work. Confirm that child windows retain standard title bars. The test package was 0.5-test.9.
4. Run `--studio-verify <existing-output-directory> titlebar <directory-containing-FUJI200_10_3_R.ARW>`. This isolated test captures both interface languages and the close confirmation without exporting images. Use `layout` and `compact` for additional main-window checks with actual RAW files.

### 0.5-test.8 — Independent flat-field correction

The 0.5-test.6 layout remained. **Flat field** appeared below the vignetting switch in **Lens correction** on the left. Neither a CCM nor a lens database match was required.

1. Choose the correct input and output modes. Remove the film and photograph the evenly lit blank panel. Keep the camera body, lens, focal length, aperture, ISO, crop, magnification, focus, panel distance, mask and lighting ratios unchanged. Avoid obstructions, banding and overexposure. A faster shutter is fine for the blank panel. Lab can verify only settings recorded in the RAW; it cannot infer actual lighting or physical placement.
2. Before starting folder monitoring, click **Load flats…**. For white or mixed RGB light, choose one reference shot in the matching mode. For three-shot capture, select all three together, preferably named `Flatfield_1_R`, `Flatfield_2_G` and `Flatfield_3_B`. If filenames and color measurements are ambiguous, assign the RGB order using the displayed file list. A failed load leaves the existing flat field intact.
3. A successful load enables the flat field automatically. Hover over **Change…** to see filenames. Lab applies only one correction, in order of priority: independent flat field → measured output flat field in the CCM preset → lens database vignetting correction, if enabled and available. Turning off the independent flat field restores the other rules. To disable all brightness correction, also turn off vignetting and use a CCM without an output flat field. Distortion and lateral chromatic aberration are independent. Native linear TIFF and DCP profiling DNG bypass these corrections.
4. The same rules apply to current, selected and all frames, auto-export on import and watched folders. Keep reference captures separate and load them before importing film. New imports and folder monitoring exclude the loaded reference paths but do not remove frames already in the workspace. Stop monitoring before replacing references. Recipes store the current reference; queued jobs keep their original settings. **×** clears only the current reference, without deleting RAW files or affecting other recipes.

#### Mac integration and verification

- The `feature/independent-flatfield-058` branch was based on the restored 0.5-test.6 layout. Review any Mac compatibility changes on a working branch and reconfigure as described in [Developing on macOS](#developing-on-macos). The package version was 0.5-test.8. Camera communication, lens database, CCM solver and output formats were unchanged.
- `StudioWindow.qml` handled bilingual controls and channel confirmation; Studio generated flat fields in the background. `studio_flat.hpp` reused the existing `measured` checks, FilmFlat gain maps and compression format. `raw_channel_assignment.hpp` shared the CCM identification rules. Relative gains multiply each native linear RGB channel before geometry, chromatic aberration and color processing. This does not directly normalize the blank panel to white or invert negatives.
- Independent flat fields are stored in `flat-fields/` under the application data directory. `studio05.json` and conversion recipes record optional `flatProfile` and `flatEnabled` fields. Lab checks the content digest, input type and RAW metadata, stopping that frame on corruption or mismatch rather than silently applying the wrong correction. Original panel captures are not included in the source. Reload them on Mac instead of copying only the Windows queue configuration. Check macOS multiple-selection order, file permissions, Retina scaling and menu display.
- Windows real-sample checks used `--studio-verify <output-directory> <case> <Illuminant-Test-directory>`. `flattri` checked automatic assignment, mutually exclusive switches, native-output bypass and TIFF snapshots. `flatmix` used `0_2_RGB`. `flatbatch` used the same blank panel and three mixed-light film captures in the root directory, producing three TIFFs. `rejectwhite`, `rejectflat` and `rejectmix` covered `0_1_W` with an excessively bright G channel and two single-shot blank panels from the chart folder. A positive `flat` test requires a separate sample folder with valid `0_1_W.ARW` and matching `FUJI200_10_1_W.ARW`. The available white-light samples verified rejection only, not a successful load.

### 0.5-test.6 — Earlier updates

- The preview information bar showed the camera, lens and settings on the left and **Before / Split / After** and **1:1** on the right. The tooltip no longer repeated the lens. Light calibration wizard buttons lost their arrows; Windows child windows no longer repeated the app name.
- Lens matching required a unique combination of camera, mount, sensor format and lens name. Upgrading enabled the three workspace corrections once; users could then disable them. A measured flat field bypassed vignetting; native output bypassed all three. If matching failed, a manual choice for the current frame was filtered by focal length and available parameters. For unknown cameras, users had to check mount and format. Without applicable parameters no correction was applied. A manual selection followed that frame into the queue without affecting other frames or existing jobs.
- Single-shot white and mixed RGB file details each occupied one line. Single-shot previews, the corner magnifier and the main **Before** view used camera white balance and the color matrix. White balance was saved before LibRaw processing. Preview brightness used the G gain as its reference without content-based stretching. Calibration still fitted raw linear sensor values without applying camera white balance twice. Three-shot composites did not use single-shot transforms. White in the preview does not establish RAW clipping. Uncalibrated TIFFs preserve highlight headroom and may differ in brightness from camera previews.
- See [Developing on macOS](#developing-on-macos) for macOS builds. Packaging read the app version automatically. Windows child-window decoration applied only on Windows. Mac and Windows used different LibRaw versions, so white balance display and chart fitting still needed comparison using identical real RAW captures.

### 0.5-test.2 — Workspace changes

- Studio became the sole workspace. The three top-bar panel buttons, legacy entry points, old `Main.qml`, legacy UI instances and hidden settings panel were removed. Three-shot compositing and previews reused existing processing functions. The left, right and bottom arrows pointed in the direction of the next movement. Handles remained clickable when panels were hidden.
- A 256-bin RGB + Y preview histogram appeared at the top right, with thin gradient lines sharing a logarithmic vertical scale. White Y represented relative luminance calculated after sRGB decoding and re-encoded onto the sRGB horizontal axis. Background processing computed **Before** and **After** separately. **Split** always showed the entire calibrated image's histogram, excluding zoom, divider and interface elements. It was not a RAW clipping indicator. Switching frames first cleared the previous histogram.
- The filename moved to the top bar. Centered above the preview were camera, lens, focal length, aperture, shutter speed, ISO, applied corrections and estimated out-of-range values in the target TIFF color space. Three-shot groups used the G frame. Missing EXIF values were not invented. The panels changed to dark graphite gray with mint status indicators.
- Automatic lens recognition was enabled by default. New workspaces requested all three corrections; existing configurations and queued tasks retained their settings. Three switches controlled the requests. The preview header and left sidebar showed actual corrections. Missing data meant skipping the correction, never substituting a similar lens. With automatic recognition off, users could specify an exact lens database name. The vignetting switch was disabled when a synchronized flat field was active. Native outputs did not bake in lens corrections.
- Cross-platform changes added `qml/PanelGrip.qml` and `qml/StudioHistogram.qml` to `CMakeLists.txt`. Other synchronized changes covered `src/studio.*`, `studio_optics.hpp`, `main.cpp`, color functions, `StudioWindow.qml`, theme controls, calibration preset deletion events, the About window and tests. No additional libraries were required. Use a clean Mac build directory and check Retina histogram curves, collapse in all three directions, input methods and narrow windows in both languages. The Mac packaging script read the version from the app.
- `tests/studio_verify.hpp` introduced `layout` and `compact`. Using the previous release's `003` test preset and real `FUJI200_10` captures in an isolated state, these checked total pixel counts for all four histogram curves before and after calibration, automatic lens matching, flat-field exclusivity and panel opening and closing.

</details>

<details>
<summary>Implementation, platform checks and test limitations</summary>

### Workspace verification on 0.6

Windows uses a corner radius of 5 logical pixels in a normal window and square corners when maximized or full screen. AppKit handles window edges on macOS. Switches and swatches use `ControlSurface`. The device logo is clipped to rounded corners before display, without GPU effects.

On macOS, check that the eyedropper samples original pixels on Retina displays and when moving between displays of different pixel densities. Hold down an arrow key, collapse the filmstrip and switch languages. The final preview should match the current frame. Relevant desktop checks include `lightcoach`, `lightsim`, `filmnav`, `selectedbatch`, `profiles` and `flatbatch`.

### Code changes since 0.4-test.3.14

| Files | Changes and rationale |
| --- | --- |
| `src/main.cpp`, `qml/StudioWindow.qml`, `qml/SettingsWindow.qml` | Studio now defaults to a three-column layout with collapsible panels for different screen sizes. It supports two interface languages, split-view comparison, filmstrip selection, automatic processing and a separate device window. The old workspace and export settings were removed. |
| `src/studio.hpp`, `src/studio.cpp` | Handles sessions, job snapshots, recipes, watched folders, retries, state saved via `QSaveFile`, temporary output directories and final writes that never overwrite existing files. State lives in Qt’s `AppDataLocation/studio05.json`. Recipes refer to files by name; each queued job pins the calibration contents by SHA-256. |
| `src/trichrome_controller.cpp`, `src/desktop_decoder.*` | Reuses the existing three-shot decoding, compositing and display paths. Single shots use native RGB in the same RAW coordinate system without a second demosaicing pass. The camera rendering path is used only when no CCM is active or for before/after comparisons. |
| `src/ccm_calibration_controller.*`, `src/calibration_profile.hpp`, `qml/SpectralCalibrationDialog.qml` | `input_kind` distinguishes `tri`, `white` and `mix`. For single shots, `capture_count=1` and the three records represent the R, G and B planes of one frame. Older profiles without this marker default to three-shot capture. Single shots use a separate pipeline, `single-camera-rgb-v1`. Profiles cannot be applied across pipelines. |
| `include/softloaf_trichrome/ccm_calibration.hpp` | Keeps the initial white-point-constrained linear fit if numerical optimization produces a worse result. The negative mode’s Y lock and the definitions of the reversal and standard modes are unchanged. |
| `src/studio_optics.hpp`, `third_party/lensdb` | Parses common lens models directly from read-only XML resources. No network connection or additional GLib installation is required. |
| `src/export_writer.*`, `src/color_management.cpp`, `src/qt_path_utils.hpp` | Handles 16-bit TIFF settings, ICC curves, EXIF, compression and long paths. Corrects the argument order for the breakpoint and linear coefficient in the LittleCMS sRGB decoding curve. |
| `CMakeLists.txt`, `tests/`, `tools/package_windows_mingw_inno.ps1` | Adds missing Qt GUI, DNG and logging dependencies to test targets and repeatable tests for chart 003 data, session recovery and watched folders. Windows packages no longer ship six unused OpenCV modules. License files are included. |

### Developing on macOS

Use the complete source tree from the shared branch and a separate build directory. For toolchain requirements, signature checks and test commands, see [Building on macOS 14 and later (Chinese)](MACOS14_BUILD_ZH.md). Transfer calibration presets through the app’s import and export controls rather than copying Windows AppData. Keep the bundled Adobe DNG SDK, JPEG XL, lens database and color chart resources. Store keys, photos and local test artifacts outside the repository.

### Test data and limitations

The Windows tests used reference measurements for transmissive chart 003 and images taken with a Sony ILCE-7RM5 and a 105 mm lens. The tests fitted profiles on the same chart, saved and reloaded them, then converted `FUJI200_10`. Sampling used the central 20% of each patch. See `StudioChart` in `tests/calibration_metadata_test.cpp` for the horizontal flip and four corner coordinates. Measurements for other chart numbers cannot substitute for the chart 003 reference table.

| Input | Standard ΔE00 | Negative ΔE00 / leave-one-out | Reversal ΔE00 | Flat-field correction |
| --- | ---: | ---: | ---: | --- |
| White light | 1.76 | 1.53 / 1.89 | 1.37 | Off; 66.17% of green samples were at or above 99.5% of full scale |
| Mixed RGB light | 3.16 | 2.27 / 2.84 | 1.42 | Off; 51.16% of green samples were at or above 99.5% of full scale |
| Three-shot RGB | 3.43 | 2.31 / 2.87 | 1.52 | Measured flat field also applied to film frames |

The ΔE00 values are mean errors on the chart used for fitting. The leave-one-out results are an internal cross-check. Negative and reversal modes optimize for different targets. After reshooting the blank panel in single-shot mode, refit the calibration. Do not treat the old profile as one based on a measured flat field. These tests do not establish accuracy on independent reshoots, geometric accuracy at macro distances or hardware stability.

The built-in test entry points are for development only. Use an empty output directory or one reserved for tests. **Do not run these tests in a production directory.** The watched-folder test copies sample files into the test output directory, so allow enough disk space.

1. Run `calibration_metadata_test --chart <input-root> 003参考.txt white <output-directory>`. Repeat with `mix` and `tri` in place of `white`.
2. Launch the application with `<app> --studio-verify <output-directory> <mode> <input-root>`. Common modes are `ui`, `white`, `mix`, `tri`, `uncal`, `hot`, `resume`, `layout`, `compact`, `optics`, `chartview` and `lightguide`.

The `optics` test uses the bundled lens database. The `chartview` test requires `色卡采样/000003_RGB.ARW` under the input root.

</details>

# RGB light calibration · Trichrome Lab 0.6

[中文](LIGHT-CALIBRATION-ZH.md) · [Workspace and RGB grouping](WORKSPACE-EN.md) · [Home](../README.md)

Open **Calibrate light** in the main window. You control the camera settings and shutter. Trichrome Lab can pick up new files as your tethering software saves them.

**Looking for your previous settings?** On the **Camera** screen, below the two camera choices, open **Lamp presets** to see the panel model and R, G and B percentages. Open **Records** to review calibration details. You do not need to select a camera or import the files again.

## Take the first shot

1. **Color camera:** Choose how you plan to photograph the film (**Three shots** or **Single shot**), then select **Align to light source** or **Align to film base**. For either capture method, turn on all three lights and take **one mixed-light RAW (MIX) per calibration round**. A color camera set to a black-and-white picture style is still a color camera.
2. **Monochrome camera:** For a true monochrome sensor, turn on only one light at a time. For a blank panel, shoot **G → R → B**. For film base, shoot **B → G → R**. These orders are for calibration, not the usual R → G → B film capture sequence. Set the shutter speed using the first light and keep the same exposure for the other two. Do not include a green focusing frame in the calibration set.
3. **Prepare the reference.** For a blank light panel, switch to manual focus (MF) if autofocus fails. For film base, use an unexposed, developed piece of film from the same roll. The roll ID is optional when saving levels alone but required for independent verification of a film-base set. Keep camera position, magnification, focus and light distance fixed.
4. **Set the camera.** Use manual exposure (M), turn off Auto ISO, choose your lens's sharpest aperture (usually **f/4–f/8**) and set the lowest native ISO (e.g. 64, 80 or 100). Set color cameras to **5500 K** throughout calibration. Keep exposure fixed within each set and adjust the lights according to the readings.

| Reference | AIR starting levels (R / G / B) | PRO starting levels (R / G / B) | Color camera reference channel |
| --- | --- | --- | --- |
| Blank panel | 50% / 100% / 10% | 50% / 100% / 50% | Green (G) |
| Film base from the same roll | 50% / 50% / 100% | 50% / 50% / 100% | Blue (B) |

Enter whole percentages from 0 to 100. Zero means off. During a session, the app remembers settings separately for each panel model and reference. **Defaults** resets the form only, not the hardware.

## Read the light levels and import files

- **AIR:** Connect in **Device control**, then select **RGB AIR** in the calibration window. Protocols 1.3 and 1.4 are supported. When the device is idle, the app reads the levels automatically without changing the channel switches. A channel that is off can still have a nonzero stored level, so check which lights are actually on.
- **Applying AIR levels:** Only **Apply to AIR**, **Apply all** or the single-light control sends your adjustments to the device. **Apply all** turns on every channel with a nonzero level. Wait for the app to verify the settings before shooting. Leave the panel powered for at least three seconds after applying changes. Background status checks do not repeatedly disable the apply button. If verification times out or the levels differ, the app requests status once more without resending the write command. If the device rejects the change or verification still fails, check all three switches and live levels.
- **PRO:** Adjust the panel manually and enter the actual percentages in the form. Each file captures a snapshot of the levels **at import**, so wait for the file to arrive before changing the lights. Later readings or edits do not change the previous shot's record or recommendations.
- **Manual import:** Choose the current RAW or drop it into the calibration window. Import a fresh file after each retake. For monochrome capture, check the active light first. **Levels at import** reflects the device or form at import time. The software cannot recover past light levels from an older RAW.
- **Tether folder:** Click **Choose capture folder…** and select the directory where your capture software saves RAWs. Existing files are skipped. New files are imported once stable across two scans. Select the correct file manually or ignore the batch if several files arrive together, file labels conflict, levels change during a write, or the AIR light state does not match. An overwritten file counts as a new shot only if its contents change.
- **Load named set…:** Use a common group ID followed by `_R`, `_G`, `_B`. Numbered sets can use `_1_G`, `_2_R`, `_3_B` for a blank panel or `_1_B`, `_2_G`, `_3_R` for film base. Older sequences `_1_R`, `_2_G`, `_3_B` and `_2_RGB`, `_3_R`, `_4_G`, `_5_B` are also recognized.
- **Industrial monochrome TIFFs:** A set can use `_1R.tiff`, `_2G.tiff`, `_3B.tiff` or the `.tif` extension. Files must match in dimensions and bit depth. Use single-page, top-left orientation, strip-based grayscale TIFFs with unsigned 8- or 16-bit samples and zero representing black. Use linear grayscale data without gamma correction or automatic contrast. Check exposure consistency manually if metadata is missing. The app does not invent shutter speeds or ISO values. A color chart can be imported, but a full chart cannot replace a uniformly lit blank panel.

## Read the results and adjust the lights

1. **Align to light source (Panel).** Use a uniformly lit blank panel. No selection is needed. For color cameras, compare the three main histogram peaks. For each monochrome RAW or TIFF, the app uses the median linear value in the central 20% of the image width and 20% of its height. Bright edges therefore do not set the reading. The entire frame is still checked for black and white clipping. If you see an uneven-lighting warning, treat the readings as provisional. Remove any chart or film, check for obstructions and light leaks, then retake.
2. **Align to film base (Film base).** For monochrome cameras, load all three files before sampling the color composite. Use **Select film base** to draw a box over unexposed film from the same roll, avoiding sprocket holes, edge markings and image detail. The default reading is the mean inside the box. For a smaller sample, choose **Eyedropper** and click inside the box to average **8 × 8 original image pixels**. All channels use the same location, not screen colors. Retakes reuse the selection. Redraw it if the framing changes. White borders outside the selection do not affect the result.
3. **Adjust the lights, not the exposure.** For example, “R −20, B +10” means lower red by 20 percentage points and raise blue by 10. When aligning to film base, you can change two levels in one round. If blue is still weak at 100%, the app may suggest lowering both red and green. Steps of 2, 10 or 20 points are starting adjustments. On a color camera, take another MIX shot. On a monochrome camera, retake each adjusted channel separately, with only that light on.
4. **Look for “Calibration passed”.** The three channels are close enough to save and use. Do not change shutter speed just to hit a particular number. The app rounds the midpoint between the highest and lowest readings to the nearest integer. Each channel must be within 2 units of that midpoint, and exposure, uniformity and channel checks must also pass. Both **63 / 64 / 66** and **120 / 121 / 123** meet the alignment criterion.

For a color MIX shot, the histogram peaks and preview use the as-shot white balance recorded in the RAW. The app subtracts the black level, normalizes to the white level, then applies gains of R/G, 1 and B/G relative to green. Missing gains default to 1. Check that the camera is set to 5500 K yourself. Clipping is always evaluated on the original sensor signal.

Click **EV** to switch the horizontal axis to exposure stops. The green or blue reference peak for this shot becomes 0 EV. Each curve is scaled to its own peak height. Compare **horizontal position**, not height, to judge brightness. The values below the graph stay linear and show actual readings even above 255.

## Save the calibration

Enter an optional name above the orange **Finish & save** button, then click it. Once saved, automatic import stops. The app saves two items locally:

- **Calibration record:** The readings and shooting settings for this session, available under **Records**.
- **Lamp preset:** The actual R, G and B percentages and panel model. If a preset with the same name exists, the app adds a suffix rather than overwriting it. For PRO, the preset uses the values you entered manually. When recalling it, set those values on the panel yourself.

## After calibration

- **Color camera, blank panel:** Photograph the blank panel and use that frame to set a custom white balance in the camera. Use manual focus if autofocus fails.
- **Color camera, film base:** Keep white balance at 5500 K when photographing the film.
- **Monochrome camera:** For either reference, simply save the calibration.

When digitizing film, **adjust exposure with shutter speed only**. Keep the aperture, ISO and light levels fixed.

## Lamp presets and three-shot records

### Save light levels without software gains

To save just the panel model and three percentages, click **Save as…** under **Lamp preset** on the left, enter a name and click **Save in app**. Load or delete these presets in **Lamp presets**. Replacing a preset with the same name requires confirmation. Loading a preset changes only the form, not the device. These presets are separate from the switch and timing presets in **Device control**.

For a three-shot calibration, check the file order after loading all three shots, then select **Confirm group, roles and order**. Once the readings pass, click the orange **Finish & save** button. This record needs no independent verification and provides no software gains. TIFF records without camera information cannot supply gains for compositing.

### Measure and verify software gains

1. Click **Measure for verification…** on the right, then **Start verification**.
2. Keep camera position, exposure, light levels and the sampling area unchanged. Take three **new** shots in the same order and select **Verify set**. Renamed copies of the first set are not accepted.
3. The app applies the first set's gains to the new reference and checks that the spread between the corrected channels is no more than **2%**.
4. Once verified, select **Confirm recorded levels**, enter a name and click **Save verified record**.

### Apply three-shot balance

Only true monochrome captures or legacy per-light records can provide three-shot gains. Color MIX calibration is for adjusting the lights.

In the main window, select the matching sensor, three-shot capture and either **TIFF · Output ICC** or **DNG · Rendered**. Open **Records**, check the optical setup, light levels, reference and roll ID, then confirm the match and click **Apply balance**.

Software balance and CCM cannot be active together. Native TIFF and DCP profiling bypass both. Each queued job retains its own settings. Confirm the match again after restarting the app, loading an export recipe or changing the device setup. When offline, check camera position, light levels and roll ID yourself.

### Pause or retake

**Back** returns to the options. Select the same workflow to continue. Use **Save draft** before changing the workflow or panel model. Clearing measurements does not delete originals from disk. Drafts and records are stored locally under `Qt AppDataLocation/LightCalibration`.

## Profiling and file delivery

After calibrating a color camera against a blank panel, set a custom white balance in the camera. Lock the optical setup, light levels and exposure, then photograph a transmission color chart separately for DCP, ICC or CCM creation. Film-base alignment improves the signal-to-noise ratio of the weaker channels for a specific roll. Check it again when you change rolls. **Do not use film-base alignment for DCP or ICC profiling.**

**Check files…** is independent of the exposure guide. For each light source, photograph the blank panel and set the camera white balance. Photograph the chart, remove it and take another blank-panel frame for the flat field. You can set exposure separately for each source. Verify that the chart has been removed and that the optical setup has not moved.

| Panel | Files to check | Files to deliver |
| --- | --- | --- |
| AIR | 3 under mixed RGB light: white balance, chart, flat field | 2: MIX chart and flat field |
| PRO | 6: repeat the same sequence under a separate white light | 4: chart and flat field for each light source |

Keep the white-balance RAWs locally. The app saves a checklist only. It does not create or upload DCP or ICC profiles.

## Implementation and porting notes

### Metering and processing

- `light_meter.cpp` reads R/G1/G2/B or Y from LibRaw's integer sensor buffer. It retains black and white levels, mean, median, 99.9th percentile, clipping rates and regional maxima. Files with unknown levels, baked-in white balance, X-Trans, special nonlinear encoding or non-original CFA data are preview-only, and only if a thumbnail is available.
- Color calibration uses `mode=quick` and the `MIX` slot. The planned capture method is `capture=tri` or `capture=single`. Histogram peaks are stored in `balancePeaks`; sensor readings remain in `planes`. Older records without peaks fall back to the original channel maxima. Legacy `fine` mode is retained only for compatibility.
- Blank-panel alignment for monochrome files uses `planes[0].median`. Each frame's `scanMax` and clipping rates are checked separately. Film-base alignment uses the raw mean over the same region in each file. The RGB preview is for positioning only.
- Industrial monochrome TIFFs supply grayscale samples directly. Three-shot gain measurements for camera RAWs use StudioTri compositing. Given raw channel signals `s`, the gains are `g = min(s) / s`. They are applied once after linear compositing and before lens and color transforms. Independent verification reuses the original gains, with a 2% limit on neutral spread.
- `light_calibration.*` handles light-level snapshots, duplicate detection, independent verification, records and watched folders. `light_delivery.hpp` checks files for delivery.

### AIR communication and cross-platform checks

- `rgb_light_controller.*` handles AIR protocols 1.3 and 1.4. A read sends `0x20` and requires a successful acknowledgment with the matching sequence number plus a `0x83/01` status event before extracting individual levels. A write sends `0x03` with an on/off flag and brightness from 1 to 100 for each channel. After acknowledgment, the app reads status and compares each effective output, counting disabled channels as zero. Failed writes are not retried automatically. A matching readback confirms only the current settings. Keep power on for three seconds before switching off. Disconnecting manually in **Device control** sends a lights-off command.
- Windows and macOS share Qt/C++ code. See `CMakeLists.txt` for resources and test targets. `LightCalibration/lamp-presets.json` stores panel models and levels by preset name. Git does not sync personal presets. Drafts and records retain their earlier format, with added measured references and per-shot levels. When porting, check LibRaw CFA phase and levels on both platforms, Retina selection coordinates, Chinese file paths, serial-port permissions, disconnection and persistence after power loss.

### Test history and limits

Previous Windows checks covered the earlier workflow. The `light_meter`, `light_advice` and `light_delivery` CTest cases passed along with the eight original tests. For development, pass `--studio-verify <output-directory> <mode> <sample-root>` to the application.

| Mode | Coverage |
| --- | --- |
| `lightguide` | Mode selection, presets and minimum-size windows in Chinese and English |
| `light` | Single MIX draft and rejection of renamed copies |
| `lightfine` | Legacy mixed-light workflow with four unordered shots |
| `lighttri` | Actual compositing of three photographed flat fields |
| `lightsim` | Two synthetic DNG sets: independent verification, saving, applying gains and invalidating them after a light change |

Synthetic tests do not replace repeated measurements on hardware. One MIX capture measured approximately 0.098 / 0.268 / 0.167; the prediction from separate lights under the same conditions was about 0.102 / 0.285 / 0.189. Without light-response curves and an ambient reference, the difference cannot be attributed to a specific device. A separate three-shot flat-field set gave raw readings of 0.262308 / 0.785282 / 0.664645 and only a preliminary fit. Further checks require fresh reference captures, both PRO and AIR, a true monochrome camera, different film bases, a physical Mac and everyday film scans.

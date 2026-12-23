.pragma library

// Translate at display time so open windows follow the language switch.
// Leave file paths, chart IDs, preset names and diagnostic codes intact.
var messages = {
    "缺少相机颜色矩阵，暂用传感器原色预览，可继续分析":"No camera matrix. Showing sensor colors; you can still analyze the chart.",
    "平场预设损坏或尺寸不匹配，请重新保存预设":"Damaged flat data or incompatible dimensions. Save a new preset.",
    "平场与当前图像尺寸不匹配":"Image dimensions do not match the saved flat field.",
    "三色系统颜色校准已关闭":"CCM disabled",
    "校准传感器模式不匹配，请先切换 monochrome / Bayer 模式":"Select the sensor mode used for this preset.",
    "请选择传感器类型并载入色卡定义":"Choose a sensor and load the target reference.",
    "拜耳模式: 三张拍摄将 demosaic 后提取对应通道":"Color RAW: extracting the corresponding channel from each capture.",
    "单色模式: 三张拍摄按单通道灰度读取":"Monochrome: each capture supplies one channel.",
    "无法打开 IT8 文件":"Cannot open the IT8 file.",
    "仅支持明确的 D50 / D65 XYZ 参考数据，不能猜测其他测量光源。":"Use D50 or D65 XYZ reference data.",
    "IT8 文件缺少 DATA_FORMAT 段":"IT8: missing DATA_FORMAT.",
    "IT8 文件缺少 SAMPLE_ID / XYZ_X/Y/Z 列":"IT8: missing SAMPLE_ID or XYZ columns.",
    "IT8 文件缺少 DATA 段":"IT8: missing DATA.",
    "IT8 数据行列数不足":"IT8: incomplete data row.",
    "IT8 色块编号必须为 A1、A2 等行列编号":"IT8: use patch IDs such as A1 and A2.",
    "IT8 文件没有有效的色块数据行":"IT8: no valid patch data.",
    "IT8 NUMBER_OF_SETS 与实际色块数量不符":"IT8: NUMBER_OF_SETS does not match the patch count.",
    "IT8 色卡定义无效":"Invalid IT8 reference.",
    "无法打开色卡文件":"Cannot open the target file.",
    "请选择一张相机 RAW":"Select one camera RAW.",
    "请选择一张光源 RAW，不能使用色卡原图":"Select one flat RAW, not the chart capture.",
    "请一次选中 R、G、B 三张 RAW 文件":"Select three RAW files together: R, G and B.",
    "请选择三张不同的相机 RAW，光源图不能使用色卡原图":"Select three different RAW files. Do not use chart captures as flats.",
    "请确认 RGB 顺序":"Check the RGB order.",
    "正在读取光源图…":"Loading flat-field data…",
    "正在读取色卡图…":"Loading chart data…",
    "色卡与光源图的像素尺寸必须一致":"Chart images and flats must have the same dimensions.",
    "读取失败，请重新选择三张 RAW":"Could not load captures. Select three RAW files again.",
    "读取失败，请重新选择一张 RAW":"Could not load the capture. Select one RAW file again.",
    "请确认通道顺序":"Confirm the channel order.",
    "已应用 RGB 实拍平场":"Measured RGB flats applied.",
    "已应用实拍平场":"Measured flat applied.",
    "已根据外围灯板估算平场":"Flat field estimated from the exposed edges.",
    "外围灯板信息不足，已跳过自动平场。可载入光源图":"Auto flat skipped: insufficient exposed backlight. Load flat-field data if available.",
    "请先载入色卡定义":"Load a chart reference first.",
    "请先载入一张色卡 RAW":"Load one chart RAW first.",
    "请先载入全部三个通道":"Load all three channels first.",
    "请先对齐角点":"Align the corners first.",
    "无法确认三张 RAW 的拍摄元数据":"Could not read all three capture records.",
    "无法确认色卡 RAW 的拍摄元数据":"Could not read the chart capture metadata.",
    "尚无可保存的校准结果":"Analyze the chart before saving.",
    "无法写入校准文件":"Cannot write the preset.",
    "校准保存失败，未提交文件":"Could not save the preset.",
    "验证前请载入另一组色卡 RAW、同一参考数据并对齐角点。":"Load a second chart capture and the same reference, then align the corners.",
    "无法打开校准文件":"Cannot open the preset.",
    "参考文件与保存校准时不同，请载入同一份色卡参考数据。":"Use the same reference file as the saved preset.",
    "校准文件缺少三通道拍摄记录":"Missing RGB capture records.",
    "校准文件缺少色卡拍摄记录":"Missing chart capture metadata.",
    "请使用与保存预设时相同的平场模式":"Use the flat-field mode saved with this preset.",
    "请使用预设保存时的采样方式和采样比例":"Use the sampling method and size saved with this preset.",
    "验证采样失败，请检查角点":"Sampling failed. Check corner alignment.",
    "参考归一化尺度无效":"Invalid reference scale.",
    "验证色块过曝或数据无效，请重新拍摄":"Clipped or invalid patches. Reshoot the target.",
    "删除被拒绝: 路径不在校准目录内":"Only local presets can be deleted.",
    "配置文件不存在, 可能已被删除":"Preset not found. The list has been refreshed.",
    "无法读取校准文件（上限 8 MB）":"Cannot read the preset (8 MB maximum).",
    "校准文件缺少源图或参考文件记录":"Missing capture or reference data.",
    "校准文件的内嵌参考数据校验失败":"The embedded reference failed verification.",
    "导入校准失败":"Could not import the preset.",
    "校准已导入；应用前请确认相同的光源调光方式、预设与曝光。":"Preset imported. Check lighting and exposure before use.",
    "导出校准文件失败":"Could not export the preset.",
    "校准已导出：包含参考数据、采样位置、矩阵与诊断，不包含原始 RAW。":"Preset exported with reference, sample positions, matrix and diagnostics. RAW files are not included.",
    "校准格式不兼容，请重新分析色卡并保存。":"Old or unknown preset format. Analyze the target and save a new preset.",
    "三通道色卡校准需要三张相机 RAW 文件，不支持普通 TIFF。":"Three-channel chart calibration requires three camera RAW files. Standard TIFF files are not supported.",
    "校准处理流程或目标空间不兼容。":"Incompatible calibration pipeline or target space.",
    "校准矩阵或固定通道增益缺失。":"Missing calibration matrix or fixed gains.",
    "校准数值无效。":"Invalid calibration values.",
    "校准矩阵与通道增益不一致。":"Matrix and channel gains do not match.",
    "校准矩阵退化，请检查色卡、曝光和采样位置。":"Degenerate matrix. Check the chart, exposure and sample locations."
}
function english(s) {
    if (!s) return ""
    if (Object.prototype.hasOwnProperty.call(messages,s)) return messages[s]
    return s.replace("平场与当前图像尺寸不匹配","Image dimensions do not match the saved flat field.").replace(/^色卡已载入: /,"Chart loaded: ")
        .replace(/^已载入透射测量数据: /,"Reference loaded: ").replace(", 白块 ",", white patch ").replace("D50→D65 已适配","D50 → D65 adapted")
        .replace(/^IT8 色块编号重复或超出范围: /,"IT8 duplicate or out-of-range patch: ")
        .replace(/^IT8 色块 (.+) 的 XYZ 数值无效/,"IT8: invalid XYZ for $1")
        .replace(/^IT8 色块数量 (\d+) 与 (.+) 布局不符/,"IT8: $1 patches do not match layout $2")
        .replace(/^色卡 JSON 解析失败: /,"Invalid chart JSON: ").replace(/^色卡定义无效: 色块数量 /,"Patch count mismatch: ")
        .replace(/^RAW 解码失败，请检查传感器选择：/,"RAW decoding failed. Check sensor mode: ")
        .replace(/^([RGB]) 光源图不可用.*/,"Invalid $1 flat. Check for obstructions, uneven lighting or clipping.")
        .replace(/^读取失败：/,"Read failed: ").replace(/^三张色卡的相机或镜头不一致: /,"Camera or lens mismatch: ")
        .replace(/^⚠ 色卡方向疑似不正确.*$/,"Check chart orientation and flips.")
        .replace(/^通道 (.)，第 (\d+) 色块采样失败: /,"Channel $1, patch $2: ")
        .replace(/^求解失败: /,"Fit failed: ").replace("patch_clipped_reduce_exposure","Clipped patch. Reduce exposure.")
        .replace(/^校准已保存: /,"Preset saved: ").replace(/^删除失败: /,"Could not delete: ")
        .replace(/^已删除校准配置: /,"Preset deleted: ")
        .replace("预设验证：ΔE00 平均 ","Preset check: mean ΔE00 ").replace("同名文件复核：ΔE00 平均 ","Same filenames: mean ΔE00 ").replace("，最大 ",", max ")
        .replace("校准条件不匹配：","Capture mismatch: ").replace("。请关闭此校准或重新校准。",". Disable CCM or recalibrate.")
        .replace("传感器模式","sensor mode").replace("缺少三个源图记录","missing source records")
        .replace("RGB 源图角色重复或缺失","missing or duplicate RGB channels").replace("无法读取 RAW 元数据","missing RAW metadata")
        .replace(" / DCP 与当前相机或光源方案不匹配","").replace(" / 已载入 DCP","")
        .replace(" / 合成失败：内存或解码异常",": memory or decoding error").replace(" / 合成失败: ",": ")
        .replace(/^(No DCP export timing log yet|White balance: enter R,G,B|White balance values must be in \(0,1\]|DCP composite preview opened) \/ .+$/,"$1")
}

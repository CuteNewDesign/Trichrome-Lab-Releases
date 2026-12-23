#!/usr/bin/env python3
# ============================================================================
#  generate_chart_json.py — 从 colour-science 内置数据生成完整色卡定义 JSON
#
#  用法:
#    pip install colour-science
#    python generate_chart_json.py > colorchecker24_spectral.json
#
#  说明:
#    - 使用 colour-science 内置的 ColorChecker 2005 (after Nov 2014) 光谱数据
#    - 重采样到 380-730nm / 10nm / 36点, 与 C++ 端 kCie* 表严格对齐
#    - 如果你用分光光度计实测了自己那张色卡 (更准), 把实测 CSV 替换进来即可:
#      每行 = 色块名, 后跟 36 个反射率值
#    - 透射色卡: 用透射率测量数据同样格式生成, 语义完全一致
# ============================================================================
import json

import colour
import numpy as np

SHAPE = colour.SpectralShape(380, 730, 10)   # 与 C++ kSpectralStartNm/StepNm 对齐

# ColorChecker 24 标准光谱反射率 (X-Rite post-Nov-2014 版本)
sds = colour.characterisation.SDS_COLOURCHECKERS["ColorChecker N Ohta"]
# 官方推荐较新的数据集; 可切换:
# sds = colour.characterisation.SDS_COLOURCHECKERS["colorchecker after November 2014"]

patches = []
for name, sd in sds.items():
    values = sd.copy().align(SHAPE).values
    patches.append({
        "name": str(name),
        "spectral": [round(float(v), 6) for v in values],
    })

assert len(patches) == 24, f"expect 24 patches, got {len(patches)}"

chart = {
    "version": 1,
    "name": "ColorChecker Classic 24 (spectral)",
    "rows": 4,
    "cols": 6,
    "white_patch_index": 18,
    "sample_ratio": 0.20,
    "patch_area": {"x": 0.0, "y": 0.0, "w": 1.0, "h": 1.0},
    "reference_type": "spectral",
    "wavelength_start_nm": 380,
    "wavelength_step_nm": 10,
    "patches": patches,
}
print(json.dumps(chart, ensure_ascii=False, indent=2))

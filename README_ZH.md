# Eternal Fighter Zero (EFZ 4.02) — Nintendo Switch 原生移植版 (v0.9 全 24 角色 EFZ.exe 反汇编实测版)

直接解析原版 `EFZ.exe` 全部 24 个 C++ 角色虚函数表（`0x787df8`～`0x788fb8`）及 `v[6]` 双层 `switch` 状态机，自动提取出 **1,460 条原版招式规则与 872 个 400+ 专属特效/飞行道具触发点** 生成 `source/efz_exemoves.hpp` 编入引擎（人物选择画面继续锁死一字未动）。

## v0.9 核心突破
- **全 24 角色 `EFZ.exe` 招式→特效/音效/语音逐帧映射（`source/efz_exemoves.hpp`）**：
  - 不再靠猜哪一招出哪个 400+ 特效——例如 `mizuka` `5A/5B/5C` 精确在第 1/1/2 帧触发 `pat 441/400/401` + `SE 21/20`，`kanna` `5B/5C` 精确在第 1/3 帧触发 `pat 420/421`，`nagamori` 35 处红色音符/波动、`shiori` 50 处冰晶/雪光、`kano` 75 处魔法、`ikumi` 73 处斩击、`mishio` 69 处炎波全员直接按 `EFZ.exe` 原版帧号自动触发。
- **全量 65 槽位系统音效缓存（`se_cache[0..64]`）+ 32 槽位角色语音**：直接按 `EFZ.exe` 反汇编提取的 `se_id` 与 `voice_id` 播放对应 `WAVE/SE/xx.WAV` 与 `<角色名>/WAVE/xx.wav`。
- **完整保留 v0.8 全部系统**：高低防、防槽与破防（`pat 9`）、反冲防、近身投技与拆投、二段跳/空中冲刺、1.25× 破招、倒地起身无敌、连段补正、全 23 场地 BGM + 动态图层 + B 面超杀背景、胜利结算、设置菜单、街机 8 关连战与 `stfr.dat` 通关字幕、神奈白线及全员 1px 边缘线清理。

## 上传 GitHub 编译注意
本版在 `source/` 目录下共有 4 个核心源码文件，请一并放入仓库 `source/` 目录触发云编译：
- `source/efz_assets.hpp`
- `source/efz_assets.cpp`
- `source/efz_chardata.hpp`（v0.8 新增）
- `source/efz_exemoves.hpp`（v0.9 新增）
- `source/main.cpp`

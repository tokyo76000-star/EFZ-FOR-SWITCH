# Eternal Fighter Zero (永恒格斗 4.02) — Nintendo Switch 原生移植工程 (v0.3)

## v0.3 新增内容

- **原版标题界面**：原生读取 `SYSTEM/title.dat` 与 `SYSTEM/title_ob.dat`，完整呈现原版 7 项菜单（`ARCADE`、`VS CPU`、`VS HUMAN`、`PRACTICE`、`REPLAY`、`CONFIG`、`EXIT`）及选中光效与菜单音效。
- **原版向日葵选人界面**：原生读取 `SYSTEM/chr_sel_bg.dat`（滚动蓝天向日葵背景）、`SYSTEM/chr_sel_ob.dat`（原版 3×8 头像矩阵 + 红蓝 1P/2P 平行四边形光标 + 随机 `?` 格）以及全部角色大立绘（`SYSTEM/<角色>/<角色>.dat`）。
- **模式串联**：
  - `ARCADE`：选定 1P 角色后自动随机匹配 CPU 对手开打；
  - `VS CPU` / `VS HUMAN`：依次选定 1P 与 2P 角色开打；
  - `PRACTICE`：练习模式（无限血量，按 `-` 开关判定框）；
  - 对战中按 **`+`（Plus）** 返回选人界面，选人界面按 **`B`** 返回标题，标题选 **`EXIT`** 退出返回 Homebrew Menu。

## 更新到 GitHub 编译步骤

直接把本包里的 `Makefile`、`README_ZH.md` 和 `source/` 文件夹上传覆盖到你 GitHub 仓库里（或直接复制 `source/main.cpp` 和 `Makefile`），Actions 1 分钟内会自动编出 v0.3 的 `efz_switch.nro`。

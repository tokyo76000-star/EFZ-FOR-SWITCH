# Eternal Fighter Zero (永恒格斗 4.02) — Nintendo Switch 原生移植工程 (v0.2)

## v0.2 新增内容

- **全 24 角色自动扫描**：直接把你电脑 `D:\EFZ` 里所有角色文件夹拷进 `sdmc:/switch/efz/`，自动识别，按 `ZL` / `ZR` 随时切换 1P / 2P 角色（镜像对战自动给 2P 区分色调）。
- **1P vs AI / 2P 同屏实战**：加入双方自动转身、Pushbox 身体推挤、真实 Hitbox/Hurtbox 受击判定、后退防御（减伤 + 蓝闪）、受击硬直与击退、血条 + 红血缓降 + KO 自动开下一局，以及 `WAVE/SE/` 打击与防御音效。
- **画面与图标优化**：默认关闭调试判定框（按 `-` 随时开关），并嵌入原版 `Eternal Fighter ZERO` 256×256 封面图标（`icon.jpg`）。

## 手柄按键说明（v0.2）

| 按键 | 功能 |
| :--- | :--- |
| 十字键 / 左摇杆 | 移动、下蹲、跳跃（拉后防御） |
| `Y` / `X` / `A` / `B` | 站立轻 / 中 / 重 / 特殊攻击（按住下方向出下段/扫腿） |
| `ZL` / `ZR` | 切换 1P / 2P 角色（循环遍历 SD 卡内全部已拷贝角色） |
| `L` / `R` | 切换场景背景（`bg00` ~ `bg22`） |
| 右摇杆按下（`R3`） | 开关 2P AI（关闭后可接 2P 手柄双人对打） |
| `-`（Minus） | 显示/隐藏 Pushbox（黄）、Hurtbox（绿）、Hitbox（红） |
| `+`（Plus） | 安全退出返回 Homebrew Menu |

## 更新到 GitHub 编译步骤

把本包里的 `Makefile`、`icon.jpg`、`README_ZH.md` 和 `source/` 里的 3 个文件上传覆盖到你 GitHub 仓库里即可，Actions 会自动重新编译出带图标的 v0.2 `efz_switch.nro`（`.github/workflows/build-switch.yml` 保持你刚才改好的版本不用动）。

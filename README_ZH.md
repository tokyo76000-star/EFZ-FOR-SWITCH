# Eternal Fighter Zero (永恒格斗 4.02) — Nintendo Switch 原生移植工程 (v0.1)

面向 **Nintendo Switch Horizon OS（大气层 / Homebrew）** 的原生 ARM64 `.nro` 移植工程（非模拟器），直接读取原版 `D:\EFZ` 的 `.dat` / `.pat` / `.wav` 资产。

## 1. GitHub 云端一键编译 `.nro`（电脑免装任何环境）

1. 登录 GitHub，点右上角 `+` → **New repository**，新建一个仓库（名字随便填，比如 `efz-switch-port`，公开或私有都可以）。
2. 解压本压缩包，把 `efz-switch-port` **文件夹里面的所有内容**（包含隐藏目录 `.github/workflows/build-switch.yml`、`Makefile`、`source/` 等）上传到仓库根目录。
   - **注意**：在网页端点 **uploading an existing file** 时，如果浏览器看不到 `.github` 文件夹，可以先传 `Makefile`、`CMakeLists.txt`、`README_ZH.md` 和 `source/`，然后在仓库点 **Add file → Create new file**，文件名输入 `.github/workflows/build-switch.yml`，把压缩包里同名文件的内容粘贴进去提交即可。
3. 提交后点仓库顶部的 **Actions** 标签页，等待约 1 分钟跑出绿色对勾 → 点进去在底部 **Artifacts** 下载 **`efz_switch-nro`**，解压即得 **`efz_switch.nro`**。

## 2. 拷贝到 Switch SD 卡运行

把下载到的 `efz_switch.nro` 和你电脑 `D:\EFZ` 里的对应原版目录按如下结构放进 Switch SD 卡：

```text
sdmc:/switch/efz/
├── efz_switch.nro
├── MIZUKA/
│   ├── mizuka.dat
│   ├── mizuka.pat
│   └── WAVE/
│       └── 00.wav ~ 17.WAV
├── SYSTEM/
│   └── BG/
│       └── bg00.dat ~ bg22.dat
└── WAVE/
    └── BGM/
        └── BGM00.WAV
```

插回 Switch，在大气层 Homebrew Menu 里直接启动 **Eternal Fighter Zero (Native Port)** 即可。

## 3. 手柄按键说明

| 按键 | 功能 |
| :--- | :--- |
| 十字键 / 左摇杆 | 移动、下蹲、跳跃 |
| `A` / `B` / `X` / `Y` | 触发动作帧并播放角色语音 |
| `ZL` / `ZR` | 逐组切换全部 241 组 `.pat` 动作 |
| `L` / `R` | 切换场景背景（`bg00` ~ `bg22`） |
| `-`（Minus） | 显示/隐藏 Pushbox（黄）、Hurtbox（绿）、Hitbox（红）判定框 |
| `+`（Plus） | 退出返回 Homebrew Menu |

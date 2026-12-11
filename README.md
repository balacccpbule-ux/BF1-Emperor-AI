# BF1-Emperor-AI — 战地 1 离线人机「帝皇战术 AI」独立增强模组

[![Release](https://img.shields.io/github/v/release/balacccpbule-ux/BF1-Emperor-AI)](https://github.com/balacccpbule-ux/BF1-Emperor-AI/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

> **Native x64 C++ tactical AI director & 254-bot combat movement engine for Battlefield 1 Offline (`BF1BOT` / `BF1Bot-AI-Enhanced`).**  
> 专为《战地 1》离线人机对战打造的**原生 x64 C++ 独立战术 AI 大脑**，以 3 个零冲突热可逆 Hook 叠加运行于 `bf1bot.dll` 与 `icarusky1/BF1Bot-AI-Enhanced` 之上，无需修改游戏本体文件、无需 Python 环境，双击即可挂载或随时热卸载。

---

## 核心改进特性

1. **彻底突破 `MAX_BOTS=79` 限制，覆盖全部 `0..253` 名 AI**
   - 补齐 80~254 人大局（如 50v50 / 100 人行动与征服）中 `bot_idx >= 79` 的 AI 战斗机动、战术决策与防发呆逻辑。
2. **突破/行动模式「主动反攻防守 + 动态增援」**
   - 动态监测全图最多 32 个目标点威胁度（占领进度、丢点状态、35m 内敌军数量），当一点遇袭时自动从安静点位抽调 `70%~80%` 防守兵力驰援热点（保留 `20%~30%` 留守防偷点，3 秒切换冷却防抖动）。
   - **高攻击欲望先锋反冲锋**：当旗点遇袭或掉点时，防守方不再龟缩在点后，而是直接锁定旗圈 `32m` 内真实敌军坐标暴力清点反夺；即便旗点安全，约 `55%` 先锋防守兵（突击兵 + 半数医疗/支援）也会主动迎击靠近旗点 `65m` 内的进攻方部队；交火时防守方绝不背身撤退，突击/医疗/支援主动压进对枪。
   - **无崖边排队 Bug**：所有反冲锋均直接锁定存活敌军的真实 3D 坐标（天然位于有效 NavMesh 上），其余驻守兵在旗区 `22m` 内保留原生战壕/掩体架枪行为。
3. **鼓励双方前线对冲 + 紧凑三路突击**
   - 进攻方与防守方在 `45m` 内见敌均主动压进对枪（突击兵 `0.78/0.72` 前压、医疗兵 `0.58/0.55`、支援兵 `0.48/0.42`），仅在极低血量（`< 25 HP` 且 `> 22m`）才后撤，并在旗点 `45m` 内主动锁敌对冲。
   - 距离旗点 `> 34m` 时使用更紧凑的稳定缓存侧翼转折点（`16m` 前置 / `8m` 侧展），到达或进入 `34m` 后立刻直插旗圈；占点势头（进度 `> 15%`）进一步拉升集中突击权重。
4. **防扎堆与防后点发呆（黄金角分散槽 + 实时拥挤驱散 + 前线重分配 + 载具隔离）**
   - **主动前线目标重分配**：自动接管 `goal_idx == -1` 或停留在旧战区失效旗点的 AI；突破进攻方攻下一点后立刻重分配至未占旗点，征服模式安全后点 90% 兵力自动压向前线，突破防守方提前 90m 感知进攻动向并从安静点位抽调 85% 驰援。
   - **后点发呆唤醒**：距离活跃前线 `> 26m`（侦察兵 `> 85m`）且非交火原地停留 `3.5s` 的 AI，强制分配前压分散路点并触发 `1.0s` 冲刺推进。
   - **黄金角分散 + 实时驱散扎堆**：所有旗点与对冲路点采用黄金角分散槽（`6m..16m` / `4m..11m`）并分散锁定至多名敌军；当 `4.5m` 内聚集 `>= 4` 名友军时，立刻触发侧前方 `10m..16m` 驱散路点与 `0.6s` 侧移冲刺。
   - **载具乘员完全隔离**：自动检测 `sp + 0x1D38 != 0` 的载具驾驶员与炮手并完全放行，绝不干扰 `bf1bot` / `bf1_vehicle_brain` 载具驾驶。
5. **二阶「物理脱困 + 寻路升级」防卡死体系**
   - 从 `Emp_OnFinalBotMove` 实时采集移动意图（绝不误伤正在架枪、狙击或救人的静止 AI）：既检测 `2.5s` 微观卡死（想走但位移 `< 1.5m`），也检测 `6.5s` 宏观原地绕圈/震荡（锚点位移 `< 4.5m`）。
   - 触发脱困后立即执行 `1.4s` **物理脱困动作**（先斜向冲刺+脉冲翻越/跳跃越过弹坑、矮墙与沙袋，再后撤+大幅侧滑脱离门框与死角），并逐级升级寻路目标：**局部 ±90° 绕行 -> 跟随附近正常行进友军坐标 -> 切换备用目标点**。
5. **开阔平地受击生存 + 兵种感知反罚站（保护蹲姿/架枪/狙击/医疗救人）**
   - 在旗区 `20m` 掩体圈外的开阔平地受击（HP 实时下降）时，立刻触发斜向冲刺蛇皮走位（重击触发闪避跳）并向掩体/旗内突进，绝不站在无烟平地上原地挨打。
   - **绝不打断掩体架枪与救人**：处于旗区掩体内且未受击时完全放行；未受击的支援兵（机枪架枪）与侦察兵（高点狙击）保持稳定瞄准，一旦挨枪立刻转入战斗横移；医疗兵在开阔地救人/治疗时不会被强行推离。
6. **实时战术指令热键 & 玩家倒地全力救援体系（赶过来 + 封烟 + 保护 + 强行救治）**
   - 对局中随时按键盘热键切换全军战术：
     - **`F11` (`AUTO`)**：自动智能分路 + 4 名贴身近卫（优先 2 名医疗兵）。
     - **`F9` (`FOLLOW`)**：10 人小队贴身护卫跟随玩家推进。
     - **`F10` (`CHARGE`)**：全军全线突击，压低侧翼离散度全力冲点。
   - **玩家倒地 (`ManDown`) 全力救援 + 秒救针筒（v1.0.5 强化版）**：通过原生 `BF1+0x157F190` 与 `isManDown/isRevivable` 双校验精准锁定玩家倒地状态（跳过进入部署界面立刻退出救援），瞬间清零目标 AI 旧路径 (`path_cnt`/`in_goal_core`/`garrison_hold`) 强制 A* 立即改道，启动四路协同救援：
     - **赶过来**：优先通过原生 `0x0A8F90` 装备查询筛选 `110m` 内**确认携带针筒的友军医疗兵**（不足再补 `95m` 内其余医疗兵，最多 5 名），全速冲刺贴脸至 `1.8m`（彻底移除旧版 `5.5m` 提前松手断档；若远距医疗兵已锁定但近距针筒医疗兵抵达，自动接管移交）。
     - **秒救针筒**：贴近 `<= 3.8m` 后通过原生 `0x0A8F90 + 0x0A8B00` 校验并直连写入 `SupportTask`（绕过交火拒救），同时以 30Hz 实时注入秒救加速（清空 `nav_wait`/`freeze`/`pause`、跳过 Stage-1 切枪延迟、将 Stage-2 蓄力由原生 2.5~3.0 秒压至首帧即触发 `1.0s` 满充能扎针，并自动解除 Stage-0 冻结），实现贴脸秒拉。
     - **封烟**：严格校验装备列表确为烟雾弹（`/Smoke/`）且有弹药（含刚出生 `-2` 哨兵态）的友军（`3.5m..39.0m` 内直接投掷，不足时从 `39m..95m` 拉近最多 2 名烟雾携带者），调用原生弹道投掷状态机朝玩家及来袭敌军方向连续投掷战术烟雾（最多 3 颗错峰补烟，绝不误投杀伤/毒气/燃烧弹）。
     - **保护**：抽调 `65m` 内最多 **4 名最近非医疗友军（优先突击/支援）**组成紧急护卫队——若 `28m` 内有敌军威胁，2 名猎手主动前出清敌、2 名近卫在敌我连线 `6.5m` 处卡位掩护且绝不后撤；无近敌时构成 360° 警戒圈。
     - **强行救治**：倒地期间动态绕过 `medic_safe_revive` 火力拒救限制（玩家起身、读图、禁用或卸载时自动还原）、清除 `55m` 内医疗兵对玩家的失败救治黑名单并同时归零双冷却（`+0x418` 与 `+0x70`）。
   - 玩家存活但血量 `<= 65` 时，仅调度 `45m` 内友军医疗兵前来支援治疗。
7. **零冲突 `.rdata` 槽位隔离 + 随时安全热卸载**
   - `EmperorAILoader.exe` 支持自动识别 `BF1OFFLINE.exe` 进程 PID、幂等重复挂载、实时状态监控与 `active_calls` 引用计数等待后的一键热卸载（`rollback`），不重启游戏即可还原原始字节。

---

## Hook 架构与兼容性（零冲突设计）

本模组适配 `bf1bot.dll`（SHA-256: `4516018D57128B9F563F332DD0148BAFB064581558170DB6907C097C8C10285E`），可独立运行，也与 `BF1Bot-AI-Enhanced`（30 钩步兵/载具大脑）及 `BF1-OneLife-Breakthrough` 完全共存：

| Hook | RVA (`bf1bot.dll`) | 长度 | `.rdata` 间接跳转槽 | 职责 |
| --- | --- | --- | --- | --- |
| `E1` | `0x0E5235` | 8 B | `0x28BC80` | `Emp_ScoreGoal` — 战略目标评分、突破攻防权重、势头压点与热点反攻 |
| `E2` | `0x0BB3FF` | 16 B | `0x28BC88` | `Emp_OnCombatMoveOverflow` — 突破 79 人上限的 `0..253` 全员近战走位与防守不背身逃跑 |
| `E3` | `0x133FDE` | 10 B | `0x28BC90` | `Emp_OnFinalBotMove` — 后置最终运动仲裁（开阔地受击蛇皮冲刺、兵种感知反罚站、重装 `xmm2`） |

> `.rdata` 槽位分区隔离：`bf1_loader` (`B900..B9F8`) · `bf1_ai_brain` (`BA00..BA68`) · `bf1_vehicle_brain` (`BB00..BB78`) · `OneLife` (`BC00..BC18`) · **`EmperorAI` (`BC80..BC90`)**。

---

## 快速开始（真人玩家 2 步即用）

1. 前往 [Releases](https://github.com/balacccpbule-ux/BF1-Emperor-AI/releases) 下载 `BF1-Emperor-AI-v1.0.5-win-x64.zip` 并解压到任意目录。
2. 启动《战地 1》离线版（`BF1OFFLINE.exe`），双击：
   - **[`一键挂载帝皇AI.bat`](一键挂载帝皇AI.bat)** — 自动等待游戏窗口与 `bf1bot.dll` 就绪并完成 3 钩挂载（若解压在低完整性下载目录，会自动转存至正常完整性目录 `%LOCALAPPDATA%\BF1EmperorAI` 后注入）。
   - **[`查看帝皇AI实时战况.bat`](查看帝皇AI实时战况.bat)** — 实时查看 Hook 状态、当前战术指令与各项战术计数器。
   - **[`切换帝皇AI战术指令.bat`](切换帝皇AI战术指令.bat)** — 菜单切换 `AUTO / FOLLOW / CHARGE`（对局内也可直接按 `F11 / F9 / F10`）。
   - **[`热卸载帝皇AI.bat`](热卸载帝皇AI.bat)** — 不关游戏实时热卸载并恢复原始字节。

> 如果你想要包含画质预设、多核调校、Steam 状态绑定、`BF1Bot-AI-Enhanced` 30 钩与 50v50 一命突破的完整整合包，请使用 **[BF1-Emperor-Edition](https://github.com/balacccpbule-ux/BF1-Emperor-Edition)**。

---

## 命令行用法 (`EmperorAILoader.exe`)

省略 `--pid` 时会自动查找当前运行的 `BF1OFFLINE.exe`：

```powershell
# 挂载（幂等，重复执行会自动刷新 enable）
.\bin\EmperorAILoader.exe inject --enable 1

# 查看实时战况与计数器
.\bin\EmperorAILoader.exe status

# 切换战术模式（auto / follow / charge）
.\bin\EmperorAILoader.exe order charge

# 暂停/恢复主开关（不卸载 Hook）
.\bin\EmperorAILoader.exe enable 0

# 安全热卸载并释放跳板内存
.\bin\EmperorAILoader.exe rollback
```

---

## 从源码编译

需要任意 Windows x64 MinGW-w64 / TDM-GCC / MSYS2 `g++.exe`（C++17）：

```powershell
powershell.exe -ExecutionPolicy Bypass -File .\build.ps1
# 或手动指定编译器与部署目录：
powershell.exe -ExecutionPolicy Bypass -File .\build.ps1 -Compiler "C:\msys64\ucrt64\bin\g++.exe" -DeployDir "C:\Path\To\Deploy"
```

编译产物位于 `bin\bf1_emperor_ai.dll` 与 `bin\EmperorAILoader.exe`（零警告编译）。

---

## 致谢

- [`Misaka_Mikoto_01`](https://space.bilibili.com/519603070) — BF1BOT 离线对战底层框架原作者
- [`icarusky1/BF1Bot-AI-Enhanced`](https://github.com/icarusky1/BF1Bot-AI-Enhanced) — 30 钩双大脑步兵与载具 AI 框架作者

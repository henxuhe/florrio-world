# 客户端能力路线：协议减带宽 / 新增花瓣 / 新增稀有度

目标 build：`52618caec8c835bda88ce34c17aa6214ef3f7f84`。本文件只规划客户端侧（`client/`、`tools/client/`、`docs/client/`），不改服务端文件；服务端由另一会话维护，协议变更需与其协调。约束不变：接入原 `client.js` 与原显示逻辑，不新增画面。

## 当前已有基础

- `client/wire/codec.hpp`：外层帧 codec（per-socket TX/RX 状态、100 项置换、正文 XOR），对照 `docs/protocol/fixtures/codec-original.tsv` 的 262 项检查通过（`node tools/client/native-test.mjs`）。
- `docs/protocol/transport.md`、`codec.md`、`projection.md`：外层帧、可靠命令流（`sequence:varuint + command:varuint + payload`、256 字节静态 XOR、typed I=ROTL17）、世界帧（entity header XOR203、47 个已命名 sparse 字段、minimal full radius+transform）已由原件探针与录像确认。
- `web/catalog.js`：可在不替换 wasm 的前提下改已有花瓣/怪物的原生属性与 tooltip 行；不能创建新类、新图像、新画面（见 `docs/protocol/catalog-display-hooks.md`）。

## 1. 改协议减少带宽

带宽主要来自每 tick 的世界帧实体记录：f32 坐标/半径、typed I handle、descriptor、name、各类状态字段；外层 codec 只是置换+XOR，不是压缩。可靠命令流与服务端上行都很小。

客户端需要重建的模块（按顺序）：
1. `client/wire/codec.hpp`（已完成）。
2. `client/wire/reliable.hpp`：可靠命令流（sequence/command varuint、256 字节静态 XOR、typed I ROTL17/ROTR17）——已实现，`reliable_native_test.cpp` 34 项检查通过。
3. `client/world/snapshot_decoder.hpp`：世界帧消费者 `f1568` 的等效实现（blockBytes、删除列表、实体头、字段差分流、zeroHandle、trailer）——已实现，`snapshot_decoder_native_test.cpp` 49 项检查通过。
4. `client/world/components.hpp`：组件安装器 `f2372` 与各组件解码器（transform、radius、health、petal、loot 等）——已实现，`components_native_test.cpp` 80 项检查通过（实体存储、full geometry、全部 sparse 字段、generation 删除与拒绝路径）。
5. 服务端编码器改动由另一会话配合，不在本目录。
6. `client/wire/protocol_v2.hpp` + `client/world/snapshot_v2.hpp`：协议 v2 世界帧（帧 7；协商 50/6）解码与应用——Q4 坐标/相机差分、Q12 zoom、升序 varint 句柄与删除、view 块、new/full 与稀疏字段混合记录；`snapshot_v2_native_test.cpp` 101 项检查通过。设计线格式见 `docs/client/protocol-v2-bandwidth.md`。另补齐 v1 的 field 7（player skin）与 field 48（view split list）。
7. `client/net/world_session.hpp`：单连接帧路由（外层 codec → opcode 0/1/3/5/6/7 → 事件；世界帧应用到 `EntityStore`；C→S guest hello/resume hello/协议请求/世界回执/可靠请求/可靠回执/input/ready/world_loaded builder 与连接 token 跟踪）——已实现，`world_session_native_test.cpp` 68 项检查通过（含测试内独立 S→C 编码器与 C→S 解码器，验证 v1/v2 世界帧经 codec 到实体存储的端到端路径）。
8. `client/host/session_api.h` + `client/host/session_api.cpp`：session C ABI（`florr_session_*`，含通用 `florr_session_build_request` 与 `last_error` 诊断，并经 ABI 接收 v2 世界帧），供原版 JS 宿主/后续 shim 驱动会话与帧构建——已实现，`session_api_native_test.cpp` 43 项检查通过，并加入 `client/CMakeLists.txt` 的 wasm 导出函数列表。
9. `client/net/client_requests.hpp`：C→S 全部 49 个请求命令 id 与 payload 写入器/便捷 builder（`renderer_state`、`swap_equipment`、`craft`、`assemble`、`absorb`、`select_loadout`、`chat`、`client_environment`、`fingerprint`、`buy_shop_petal`、`plinko` 等）——已实现，`client_requests_native_test.cpp` 39 项检查通过。
10. `client/world/world_view.hpp`：实体存储到渲染视角的扁平投影（`ViewEntity`，render_layer→handle 确定性排序）——已实现，`world_view_native_test.cpp` 24 项检查通过，为后续接入原客户端显示逻辑提供数据接口。
11. `client/host/content_api.h` + `client/host/content_api.cpp`：内容扩展 C ABI（注册新稀有度 id≥10、新花瓣 id≥119、查询稀有度颜色/名称与花瓣属性/计数）——已实现，`content_api_native_test.cpp` 96 项检查通过，并加入 `client/CMakeLists.txt` 的 wasm 导出函数列表与 ABI 测试。

可选减带宽方案（按影响/改动量）：
- **传输层压缩**：在 `client.js` 的 WebSocket 层启用 permessage-deflate 或 zstd 帧压缩；客户端 wasm 无需改，但需服务端配合，且二进制浮点数据的压缩率有限。
- **坐标/角度量化+差分**：transform 的 X/Y（f32，raw+12/+16）改为按实体 varint 定点差分，角度 u16 保留；需改 `snapshot_decoder`/`components` 与对应编码器，收益最大（每个移动实体省数字节）。
- **handle 紧凑化**：typed I 的完整 u32 改为 varint slot+generation；影响删除列表、parent、sparse 引用。
- **高频冗余字段降频**：clock（field 92/94）、name、metadata 等不每 tick 发送；需客户端保留旧值（sparse 已支持遗漏即保留）。
- **聚合/外推**：直线运动实体发送运动向量+ticks，客户端外推；改动最大，先不做。

验证：`data/local/recording` 录像回放（`tools/recording/protocol` 解码帧），同一输入下新解码器与原 wasm 探针输出对比；改协议后用原 `client.js` + 新 wasm 做浏览器回归（若未新增画面）。

## 2. 新增花瓣

客户端事实：目录有 118 种花瓣（ID 1..118），10 个稀有度；线上 `petal_descriptor`（sparse field 18，type varuint + rarity u8）、`petal_flags`（17）、`slot_petals`（26）、`petal_owner`（101）。原生面板直接调用同一对象的 tooltip 虚函数，每实体按稀有度切换原生类；`catalog.js` 只能改已有类的属性行与 getter，不能生成新类/图像/本地化（`catalog-display-hooks.md`）。嵌入资源在 `reference/52618cae/embedded/{i18n,maps,tiles}`。

客户端需要重建的模块：
- `client/content/petal_catalog`：ID → 原生类/属性/本地化键/图标。——已落地数据层：`client/content/petal_catalog.hpp`（118 花瓣，`PetalRegistry` 支持新增 id≥119 的定长扩展）；原生类/图像/本地化键仍待 `factory`/`render`/`ui`。
- `client/content/factory`：原生类/vtable 构造与按 ID、稀有度的分发。
- `client/render/`：花瓣贴图绘制（层、旋转、缩放）、图标。
- `client/ui/`：物品栏槽位、tooltip、装备/使用交互。

最小路径：先验证是否可复用现有类并分配新 ID（若工厂接受任意 ID 则可能只需数据表+资源）；否则重建 `content/factory` 与 `render`。服务端目录与行为条目由另一会话/服务端侧添加。

## 3. 新增稀有度

客户端事实：稀有度当前为 0..9，共 10 个；线上 descriptor 的 rarity 是 u8（协议天然可容纳更多值，加稀有度不需要改线上格式）。客户端有按稀有度切换的原生类、颜色、星级/名称本地化与属性缩放；`catalog.js` 可对已有类按稀有度展开规则，但不能创建新类/新颜色/新图标。

客户端需要重建的模块：
- `client/content/rarity_table`：稀有度数量、名称键、颜色、星级/图标、属性缩放。——已落地数据层：`client/content/rarity_table.hpp`（10 稀有度 id/key/name/article/颜色，`RarityRegistry` 支持新增 id≥10 的定长扩展）；星级/图标/缩放仍待 `factory`/`ui`。
- `client/content/factory`：稀有度 → 原生类/vtable 的映射（与新增花瓣共用）。
- `client/ui/`：tooltip、物品栏、掉落/合并显示中的颜色与星级。

服务端掉落/合并/价格等规则在服务端侧修改。

## 验证与顺序

1. 原生模块测试：`node tools/client/native-test.mjs`（本地 g++ 可跑，不产出 wasm）；当前共 14 个测试目标（ABI、codec、reliable、server_commands、snapshot_decoder、components、snapshot_v2、roundtrip_v2、content 数据层、content_api、world_session、session_api、client_requests、world_view；全部通过）。
2. wasm 构建与 ABI：`.github/workflows/client.yml`（Emscripten 3.1.64，已通过）。
3. 每恢复一个模块：原件夹具差分测试（codec 已有 262 项；后续 reliable/world 需同类夹具）+ 本地 g++ 测试。
4. 协议变更前先完成 `reliable.hpp` 与 `snapshot_decoder`/`components` 的等效实现，再与另一会话协调服务端编码器改动；v2 线格式与编码要点见 `docs/client/protocol-v2-bandwidth.md`。
5. 内容数据层：`node tools/client/generate-content.mjs --check` 校验生成表与 `data/catalog/catalog.json`/i18n 同步。

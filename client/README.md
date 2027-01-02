# 重建客户端（C++20 → wasm32）

原客户端 `reference/52618cae/client.wasm` 的源码重建工作区。目标是可读、可修改、可独立编译的 C++20 客户端，接入同版原 `client.js` 与显示逻辑；不新增画面。

## 布局

- `CMakeLists.txt`：Emscripten 独立 CMake 工程（C++20、严格数值选项、`STANDALONE_WASM=1`）。
- `host/abi.cpp`：宿主 ABI 骨架（版本号、分配器、Wasm→JS 导入往返）。
- `wire/codec.hpp`：外层帧 codec（TX/RX 状态、置换、正文 XOR），`wire/codec_native_test.cpp` 对照原件夹具做差分测试。
- `wire/reliable.hpp`：可靠命令流（sequence/command varuint、256 字节正文 XOR 密钥）与 typed I（ROTL32 17）辅助，`wire/reliable_native_test.cpp` 单测。
- `net/server_commands.hpp`：S→C 可靠命令 payload 解码（identity/profile/notice/pickup_notice/settings/initialize/craft_result/warp/lightning_arc/hit_flash/combat_number/passkey），未知命令保留 opaque tail；`net/server_commands_native_test.cpp` 单测。
- `world/snapshot_decoder.hpp`：世界帧结构解码（外层帧、删除列表、实体头与 sparse/full 记录、trailer、内嵌命令区），`world/snapshot_decoder_native_test.cpp` 单测（49 项检查）。
- `world/components.hpp`：实体存储与组件安装（full geometry、全部 sparse 字段、generation 删除），`world/components_native_test.cpp` 单测（80 项检查）。
- `wire/protocol_v2.hpp`：协议 v2 外层 opcode（请求 50 / ack 6 / 世界帧 7）与协商辅助；`world/snapshot_v2.hpp`：v2 世界帧解码与应用（Q4 坐标/相机差分、Q12 zoom、升序 varint 句柄、view 块、new/full 与稀疏字段混合记录），`world/snapshot_v2_native_test.cpp` 单测（101 项检查）。线格式见 [docs/client/protocol-v2-bandwidth.md](../docs/client/protocol-v2-bandwidth.md)。
- `content/rarity_table.hpp` + `content/petal_catalog.hpp`：由 `tools/client/generate-content.mjs` 从 `data/catalog/catalog.json` 与冻结 i18n 生成的 10 稀有度、118 花瓣数据表，附定长扩展注册表 `RarityRegistry`/`PetalRegistry`（新稀有度 id≥10、新花瓣 id≥119）；`content/content_native_test.cpp` 单测（1238 项检查）。
- `net/world_session.hpp`：单连接帧路由（外层 codec 解码后按 opcode 0/1/3/5/6/7 分发到断开/token/可靠命令/v1 世界/v2 世界/协议 ack，应用世界帧到 `EntityStore`，并提供 C→S guest hello（48）/resume hello（49）/协议请求/世界回执/可靠请求/回执/input(73)/ready(93)/world_loaded(53) builder 与连接 token/连接状态跟踪）；`net/world_session_native_test.cpp` 单测（68 项检查，含测试内独立 S→C 编码器与 C→S 解码器）。
- `host/session_api.h` + `host/session_api.cpp`：session C ABI（`florr_session_*`，含通用 `florr_session_build_request` 与 `last_error` 诊断），供原版 JS 宿主/后续 shim 驱动会话与帧构建；`host/session_api_native_test.cpp` 单测（43 项检查）。
- `host/content_api.h` + `host/content_api.cpp`：内容扩展 C ABI（`florr_content_add_rarity` / `florr_content_add_petal` / `florr_content_rarity_color` / `florr_content_rarity_info` / `florr_content_petal_info` 等），供 JS 宿主注册新稀有度（id≥10）与新花瓣（id≥119）；`host/content_api_native_test.cpp` 单测（96 项检查）。
- `net/client_requests.hpp`：C→S 全部 49 个请求命令 id 与 payload 写入器/便捷 builder（`renderer_state`、`swap_equipment`、`craft`、`assemble`、`absorb`、`select_loadout`、`chat`、`client_environment`、`fingerprint`、`buy_shop_petal`、`plinko` 等）；`net/client_requests_native_test.cpp` 单测（39 项检查）。
- `world/world_view.hpp`：实体存储到渲染视角的扁平投影（`ViewEntity`，确定性排序 render_layer→handle）；`world/world_view_native_test.cpp` 单测（24 项检查）。
- 后续模块按计划加入：`core/`、`net/`、`world/`、`content/factory`、`render/`、`input/`、`ui/`。

## 构建

```sh
node tools/client/build.mjs --config release
node tools/client/client-abi-test.mjs --wasm build/client/release/florrio_client.wasm
node tools/client/native-test.mjs   # 本地 g++ 原生 ABI + codec 差分 + reliable/server_commands/snapshot/components/snapshot_v2/content/world_session/session_api 单测
node tools/client/generate-content.mjs --check   # 校验生成的内容数据表与 catalog/i18n 同步
```

需要 Emscripten SDK（CI 用 3.1.64）。本机可用 `verify/ucrt64/bin/g++.exe` 编译原生测试模块，但不能产出 wasm32；wasm 自动构建在 `.github/workflows/client.yml` 中进行，产物为 `build/client/release/florrio_client.wasm` 与 `build.json` 清单。详见 [docs/client/build.md](../docs/client/build.md)。

## 约束

- 原客户端冻结在 build `52618caec8c835bda88ce34c17aa6214ef3f7f84`。
- 严禁在原 client 上新增画面；必须接入原 client 的显示逻辑。
- 数值行为严格：`-fno-fast-math -ffp-contract=off`，无异常/RTTI。
- 宿主导入必须显式声明并在 ABI 测试中提供，未声明的导入会导致测试失败。

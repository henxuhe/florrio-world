# 客户端自动构建

重建客户端的 C++20 → wasm32 自动构建，以及面向小型更新的增量路径。

## 结构

- `client/CMakeLists.txt`：Emscripten 独立 CMake 工程（C++20，严格数值选项 `-fno-fast-math -ffp-contract=off`，无异常/RTTI，`STANDALONE_WASM=1`，`--no-entry`）。
- `client/host/abi.cpp`：最小 host ABI 试验（版本号、分配器、Wasm→JS 导入往返）。
- `client/wire/codec.hpp`：原客户端外层帧 codec（per-socket TX/RX 状态、置换表、正文 XOR），常量来自 `protocol/builds/52618cae.json`；`client/wire/codec_native_test.cpp` 用 `docs/protocol/fixtures/codec-original.tsv` 的 500 条原件观察做差分测试（262 项检查）。
- `client/wire/reliable.hpp`：可靠命令流（sequence/command varuint、256 字节静态正文 XOR 密钥）与 typed I（ROTL32 17 / ROTR17）辅助；`client/wire/reliable_native_test.cpp` 单测（34 项检查）。
- `client/net/server_commands.hpp`：S→C 可靠命令 payload 解码（按 `docs/protocol/transport.md` 表格）；`client/net/server_commands_native_test.cpp` 单测（23 项检查）。
- `client/world/snapshot_decoder.hpp`：世界帧结构解码（blockBytes、删除列表、实体头、sparse/full 记录、trailer、内嵌命令区），`client/world/snapshot_decoder_native_test.cpp` 单测（49 项检查）。
- `client/world/components.hpp`：实体存储与组件安装（full geometry、全部 sparse 字段解码、generation 删除与拒绝路径），`client/world/components_native_test.cpp` 单测（80 项检查）。
- `client/wire/protocol_v2.hpp`：协议 v2 外层 opcode（请求 50、ack 6、世界帧 7）与协商辅助；`client/world/snapshot_v2.hpp`：v2 世界帧解码与应用（Q4 坐标/相机差分、Q12 zoom、升序 varint 句柄与删除、view 块、new/full 与稀疏字段混合记录）；`client/world/snapshot_v2_encoder.hpp`：与服务端编码规则一致的参考编码器（仅测试用，不在运行时目标）；`client/world/snapshot_v2_native_test.cpp` 单测（101 项检查）。线格式见 `docs/client/protocol-v2-bandwidth.md`。
- `client/content/rarity_table.hpp` + `client/content/petal_catalog.hpp`：由 `tools/client/generate-content.mjs` 从 `data/catalog/catalog.json` 与冻结 i18n 生成的 10 个稀有度、118 种花瓣数据表，附定长扩展注册表 `RarityRegistry`/`PetalRegistry`（新稀有度 id≥10、新花瓣 id≥119，无堆分配）；`client/content/content_native_test.cpp` 单测（1238 项检查）。重新生成：`node tools/client/generate-content.mjs`；校验：`node tools/client/generate-content.mjs --check`。
- `client/host/content_api.h` + `client/host/content_api.cpp`：内容扩展 C ABI（`florr_content_add_rarity`、`florr_content_add_petal`、`florr_content_rarity_color`、`florr_content_rarity_info`、`florr_content_petal_info`、`florr_content_custom_rarity_count`、`florr_content_custom_petal_count`），供原版 JS 宿主注册新稀有度（id≥10）与新花瓣（id≥119）、查询颜色/名称/属性；线格式天然兼容（rarity 为 u8、petal type 为 varuint）；`client/host/content_api_native_test.cpp` 单测（96 项检查）。已加入 `client/CMakeLists.txt` 的导出函数列表。
- `client/net/world_session.hpp`：单连接帧路由（外层 codec 解码后按 opcode 0/1/3/5/6/7 分发到断开/token/可靠命令/v1 世界/v2 世界/协议 ack；世界帧应用到 `EntityStore`；C→S guest hello（48）/resume hello（49）/协议请求/世界回执/可靠请求/回执/input(73)/ready(93)/world_loaded(53) builder 与连接 token/连接状态跟踪），`client/net/world_session_native_test.cpp` 单测（68 项检查，含测试内独立 S→C 编码器与 C→S 解码器）。
- `client/host/session_api.h` + `client/host/session_api.cpp`：session C ABI（`florr_session_create/destroy/receive/build_*/build_request/last_frame/protocol_version/v2_active/connected/entity_count/last_error`），供原版 JS 宿主或后续 shim 直接调用；帧构建使用 session 自有缓冲，避免重试导致 TX codec 状态错位。已加入 `client/CMakeLists.txt` 的导出函数列表。
- `client/net/client_requests.hpp`：C→S 全部 49 个请求命令 id（来自 `protocol/builds/52618cae.json` 的 `clientCommands`）与 payload 写入器/便捷 builder（`renderer_state`、`swap_equipment`、`craft`、`assemble`、`absorb`、`select_loadout`、`chat`、`client_environment`、`fingerprint`、`buy_shop_petal`、`plinko` 等）；`client/net/client_requests_native_test.cpp` 单测（39 项检查）。
- `client/world/world_view.hpp`：实体存储到渲染视角的扁平投影（`ViewEntity`：transform/radius/style/health/petal/mob/loot/name/effects/view，确定性排序 render_layer→handle）；`client/world/world_view_native_test.cpp` 单测（24 项检查）。
- `tools/client/build.mjs`：构建脚本；调用 `emcmake cmake` 配置、`cmake --build` 构建，并把产物与清单复制到 `build/client/<config>/`。
- `tools/client/verify-requests.mjs`：校验 `client/net/client_requests.hpp` 的 49 个 C→S 命令 id 与 `protocol/builds/52618cae.json` 的 `clientCommands` 完全一致（CI 与本地均可运行）。
- `tools/client/client-abi-test.mjs`：Node 直接加载 wasm，提供 `env.host_echo`，校验导出函数、内存分配/释放与往返值，并调用 session C ABI（create/build_hello/last_frame/receive 拒绝无效帧/destroy）与内容扩展 C ABI（注册/查询自定义稀有度与花瓣）；任何未声明的导入会以抛出桩提供并记录，避免静默引入宿主依赖。
- `.github/workflows/client.yml`：路径触发（`client/**` 等）的自动构建；安装 emsdk 3.1.64，先跑 `inventory.py --check`，再构建、跑 ABI 测试，上传 `client-wasm` 产物（保留 7 天）。

## 本地

需要 CMake ≥ 3.20 与 Emscripten SDK（CI 固定 3.1.64）：

```sh
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk && ./emsdk install 3.1.64 && ./emsdk activate 3.1.64
source ./emsdk_env.sh   # Windows: emsdk_env.bat

node tools/client/build.mjs --config release
node tools/client/client-abi-test.mjs --wasm build/client/release/florrio_client.wasm
```

没有 `emcc` 时 `build.mjs` 以退出码 2 结束并打印安装说明。本机（Windows，无 C/C++ 编译器）不能编译 C++，构建只在 GitHub Actions 上进行。

## 本地 g++ 原生测试

本机 `F:\florrclone\tps-review\verify\ucrt64\bin\g++.exe` 是 MSYS2 UCRT64 的 g++ 16.2.0，目标 `x86_64-w64-mingw32`：能编译并运行平台无关的 C++20 模块与单元测试，**不能产出 wasm32**（wasm 仍需 Emscripten）。该目录只有 g++/binutils，没有 cmake/make/ninja。

```sh
node tools/client/native-test.mjs
# 或指定编译器：node tools/client/native-test.mjs --gxx <g++.exe>
```

脚本用 g++ 编译并运行以下原生测试：
- `client/host/abi.cpp` + `client/host/abi_native_test.cpp`：原生 ABI 冒烟测试；`abi.cpp` 的非 `__wasm__` 分支提供与 JS ABI 测试一致的 `host_echo` 桩（`value ^ 0x5A5A5A5A`）。
- `client/wire/codec_native_test.cpp`：读 `docs/protocol/fixtures/codec-original.tsv`，逐行核对客户端 TX 编码与 RX 解码、状态推进与拒绝策略（262 项检查，0 失败）。
- `client/wire/reliable_native_test.cpp`：256 字节密钥前缀/回绕、typed I ROTL17、varuint 边界与可靠帧组包/解包（34 项检查，0 失败）。
- `client/net/server_commands_native_test.cpp`：各 S→C 命令 payload 解码、未知命令 opaque tail、截断拒绝（23 项检查，0 失败）。
- `client/world/snapshot_decoder_native_test.cpp`：世界帧解码器（空帧、删除+sparse、full、复杂字段、拒绝路径；49 项检查，0 失败）。
- `client/world/components_native_test.cpp`：实体存储与组件安装（full geometry、全部 sparse 字段、generation 删除、拒绝路径；80 项检查，0 失败）。
- `client/world/snapshot_v2_native_test.cpp`：协议 v2 帧解码与应用（量化、新实体、差分+角度环绕、绝对变换、view 块、命令尾部、拒绝路径、v1 字段 7/48 回归与记录大小对照；101 项检查，0 失败）。
- `client/world/snapshot_v2_roundtrip_native_test.cpp`：v2 参考编码器 → 解码 → 应用的往返验证（新实体、移动、相机/zoom/split、删除、字段更新、空帧、强制绝对变换、命令尾部、编码器拒绝路径；45 项检查，0 失败）。实测样例帧 44/36/32/6/15 字节；移动记录 7 B（v1 21 B）、新实体记录 17 B（v1 27 B）。
- `client/content/content_native_test.cpp`：生成数据表核对（10 稀有度 id/key/name/article/颜色、118 花瓣 id/sid/name/属性范围）与 `RarityRegistry`/`PetalRegistry` 扩展点（新增 id、重复/越界/非法输入/容量上限拒绝；1238 项检查，0 失败）。
- `client/host/content_api.cpp` + `client/host/content_api_native_test.cpp`：内容扩展 C ABI（内置/自定义稀有度颜色与名称、注册新稀有度与新花瓣、查询花瓣属性、重复/越界/空值/非法数值/容量上限拒绝；96 项检查，0 失败）。
- `client/net/world_session_native_test.cpp`：单连接帧路由（外层 codec + opcode 0/1/3/5/6/7、可靠命令 XOR、C→S builder、v1/v2 世界帧应用到实体存储、截断拒绝；68 项检查，0 失败）。
- `client/host/session_api.cpp` + `client/host/session_api_native_test.cpp`：session C ABI（生命周期、builder 帧缓冲、通用 `florr_session_build_request`、无效帧拒绝、token/协议 ack/断开事件与状态查询、`last_error` 诊断、经 C ABI 接收 v2 世界帧并更新实体计数；43 项检查，0 失败）。
- `client/net/client_requests_native_test.cpp`：C→S 请求命令 id 与 payload 写入器（varuint/cstring/blob/descriptor/typed I/f32/f64 及多字段便捷 builder；39 项检查，0 失败）。
- `client/world/world_view_native_test.cpp`：实体存储到 `ViewEntity` 的投影与确定性排序、字段映射、空存储、删除后视图（24 项检查，0 失败）。

## 产物

- `build/client/<config>/florrio_client.wasm`
- `build/client/<config>/build.json`：配置、构建类型、冻结原版 `build`（`data/client.json` 的 `build`，当前 52618cae）、wasm 大小与 SHA-256、工具链版本、`client/` 下每个源文件的 SHA-256 与大小。

`build/` 已忽略，不入库；清单让每次小更新都能追溯到具体源文件与工具链。

## 容纳小型更新

- 小更新＝在 `client/` 下加/改源文件（如 `client/net/`、`client/world/`）：把新 `.cpp` 加入 `client/CMakeLists.txt` 的 `add_executable`，同步加测试；推送后 `client.yml` 自动重构建，清单自动记录变更。
- 导出面变更：更新 `CMakeLists.txt` 的 `-sEXPORTED_FUNCTIONS` 与 `client-abi-test.mjs` 的断言。
- 新宿主导入：在 `abi.cpp` 用 `import_module/import_name` 声明，并在 ABI 测试里显式提供实现；未声明的导入会被测试捕获。
- 冻结原版升级（如未来有新 build）：用 `tools/client/inventory.py --snapshot <新快照> --out ...` 重新清册并更新 `data/client.json` 与 `reference/`；`build.json` 会记录新的 `buildHash`。

## 配置

- `--config release` → CMake `Release`
- `--config diagnostic` → CMake `Debug`
- `--out <dir>`、`--build-dir <dir>` 可覆盖默认的 `build/client/release`、`build/client/cmake-release`

## 当前范围

只有 ABI 骨架与 wire/world/content/net 基础模块：`client_abi_version()`、`client_alloc(bytes)`、`client_free(ptr)`、`client_roundtrip(value)`（调用导入 `env.host_echo` 并异或 `0xA5A5A5A5`），以及 `client/wire/codec.hpp`（外层帧 codec）、`client/wire/reliable.hpp`（可靠命令流 + typed I）、`client/net/server_commands.hpp`（S→C 命令解码）、`client/net/world_session.hpp`（单连接帧路由与 C→S builder）、`client/net/client_requests.hpp`（C→S 请求 payload 写入器）、`client/host/session_api.h` + `session_api.cpp`（session C ABI）、`client/host/content_api.h` + `content_api.cpp`（内容扩展 C ABI）、`client/world/snapshot_decoder.hpp`（v1 世界帧结构解码）、`client/world/components.hpp`（实体存储与组件安装）、`client/world/world_view.hpp`（渲染视角扁平投影）、`client/wire/protocol_v2.hpp` + `client/world/snapshot_v2.hpp`（协议 v2 世界帧）与 `client/content/`（稀有度/花瓣数据表与扩展注册表）。不含游戏逻辑、渲染或 UI；这些按 `goals/client` 与 `docs/client/capabilities.md` 的模块顺序逐步加入。

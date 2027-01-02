# 协议 v2：世界帧减带宽线格式（客户端侧设计）

状态：客户端解码/应用与单测已实现（`client/wire/protocol_v2.hpp`、`client/world/snapshot_v2.hpp`、`client/world/snapshot_v2_native_test.cpp`），服务端编码器待另一会话实现。目标 build `52618cae`。

## 1. 目标与边界

- 降低每 tick 世界帧带宽：坐标/角度用定点差分，句柄用升序增量，相机/视野单独成块且只发变化轴，实体记录不再每 tick 重复组件与几何。
- 语义与 v1 等价：句柄仍是 `slot | generation<<15`（删除必须完整句柄），稀疏字段仍是"省略即保留"，descriptor 与各字段 payload 编码不变。
- 不改原 `client.js`（外层帧 opcode 与置换/XOR 不变，靠 `codec` 加解密），不新增画面；只替换客户端 wasm 中的世界帧消费实现。
- 兼容回退：协商失败保持 v1。

## 2. 协商

在连接完成原有握手后，客户端发送外层帧（经 codec 加密）：

| 方向 | 帧 | 含义 |
| --- | --- | --- |
| C→S | `[50, 2]` | 请求世界帧使用 v2（版本 2） |
| S→C | `[6, 2]` | 接受 v2 |
| S→C | `[6, 1]`（或不回复） | 保持 v1 |

- 客户端在收到 `[6,2]` 前按 v1 解码；收到后只按 v2 解码。
- 服务端必须从接受点之后的第一帧起全部用 v2，不可混发。
- 接受后首帧必须含 `has_view` 且相机为绝对（`camera_absolute`），并建议带 `baseline`（清空客户端实体表）。

## 3. v2 世界帧线格式

外层帧（仍由 codec 加密）：`[7, epoch varuint, tick varuint, input_ack varuint, flags u8, body_bytes varuint, body, (commands)]`

- `flags`：`0x01 baseline`（应用前清空实体表）、`0x02 has_view`、`0x04 has_deletions`、`0x08 has_entities`、`0x10 has_commands`；其余位保留必须为 0。
- `commands`：仅当 `has_commands` 时存在，占 body 之后的全部字节（v1 内嵌命令区同款，客户端当 opaque 处理）；否则帧尾必须为空。
- `body` 按顺序包含可选的 view 块、删除块、实体块；解码后必须恰好耗尽。

### 3.1 view 块（`has_view`）

顶层第一字节 `vflags`：`0x01 camera_x`、`0x02 camera_y`、`0x04 zoom`、`0x08 view_flags`、`0x10 follow`、`0x20 split`、`0x40 camera_absolute`；其余位保留必须为 0。

- `camera_absolute` 置位时必须同时置 `camera_x` 与 `camera_y`。
- 相机：每轴 `svarint`（zigzag varuint），单位为 Q4（1/16 单位）。绝对帧直接设值；非绝对帧为相对上次已应用相机值的差分。未初始化前收到相对相机视为协议错误。
- `zoom`：varuint，单位 Q12（1/4096）。
- `view_flags`：u8（同 v1 field 52）；`follow`：varuint（view 实体的 follow 句柄，0 表示无）。
- `split`：`varuint count`（≤32），随后 `count` 个升序句柄：`svarint` 为相对前一个句柄的差（第一个相对 0）；句柄不得为 0 或 32770。列表替换旧值。

view 块整体等价于对隐式实体 32770 更新字段 47/50/51/52/44/48；该句柄不得出现在实体块或删除列表中。

### 3.2 删除块（`has_deletions`）

`varuint count`（≤32767），随后 `count` 个升序完整句柄，以 `varuint` delta 编码（≥1，禁止 0 与 32770）。等价于 v1 删除列表。

### 3.3 实体块（`has_entities`）

`varuint count`（≤32767），随后按句柄**升序**的记录：

1. `varuint handle_delta`（≥1，累计后不得为 0 或 32770）；
2. `u8 flags`：`0x01 has_fields`、`0x02 has_transform`、`0x04 is_new`、`0x08 arriving`、`0x10 absolute`、`0x20 has_angle`、`0x40 angle_absolute`、`0x80 has_parent`；
3. 几何/变换；
4. 若 `has_fields`：沿用 v1 字段 tag 流（`varuint((id-prev)^1)`，升序，`1` 结束）与 v1 payload 编码，但禁止 29/30/32（它们走变换块），未知 id 拒绝。

**新实体（`is_new`）**：不得带 `has_transform`、`absolute`、`has_angle`、`angle_absolute`、`has_parent`。几何字段：`u8 radius_flags`、`f32 radius`（有限）、`svarint x_q4`、`svarint y_q4`（绝对）、`varuint parent`、`u16le angle`；等价于 v1 的 components {4,7} + full geometry。`arriving` 可置位。

**已存在实体（非 `is_new`）**：不得带 `arriving`。`has_transform` 时：
- `svarint x`、`svarint y`：`absolute` 时是绝对 Q4，否则是相对上次值的差分；
- `has_angle` 时：`angle_absolute` 则 `u16le angle`，否则 `svarint` 为 int16 范围的环绕差分（`angle = (angle + delta) & 0xffff`）；
- `has_parent` 时：`varuint parent`；
- 不得出现 `angle_absolute` 而无 `has_angle`。

仅含 `has_fields` 的记录（无 `has_transform`）等价 v1 稀疏记录；`has_transform` 记录要求实体已有组件 7（由新实体几何或历史字段建立）。

q4 累加溢出、绝对相机缺轴、保留位、截断等一律整帧拒绝且不产生部分状态（解码阶段失败时不要调用应用函数；应用函数在写状态前只做可判定检查——当前实现会在检测到错误时返回 false，调用方应回退到重同步）。

## 4. 量化

- 位置/相机：Q4 = 1/16 单位，`round(value*16)`，范围受 int32 限制。`position_to_q4` 拒绝 NaN/Inf/越界；`q4_to_position` 返回 f32。
- zoom：Q12 = 1/4096，非负。
- 角度：沿用 v1 的 u16（0..65535 对应 0..2π）；差分为环差。
- svarint = zigzag 后接 varuint（与 LEB128 同族）。

## 5. 估算收益（与 v1 对照，不含外层帧头）

- 每 tick 一个移动实体的位置记录：v1 稀疏记录约 21 字节（typed handle 4 + 头 1 + 组件 tag 2 + 字段 tag+payload 13 + 结束 1）；v2 约 6–8 字节（handle delta 1 + flags 1 + 两个 svarint 各 1–3 + 角度 2 或差分 1–3）。约 -60%～-70%。
- 新实体 full 记录：v1 约 27 字节 → v2 约 12–19 字节（坐标/父句柄改 varint）。
- 删除：v1 每项 4 字节 → v2 1–3 字节。
- 每帧固定开销：v1 block 的 2 字节前后缀 + 4 字节 zeroHandle + 2 字节 trailer ≈ 8 字节；v2 为 flags 1 + body_bytes 1–2，约省 5 字节。

## 6. 服务端编码要点（供另一会话实现）

- 按连接维护"上次已发送状态"以生成差分（v1 已有 sent cache 可复用）；新连接/接受协商后先发 baseline + 绝对相机 + 新实体几何。
- 实体按句柄升序输出；每个实体按需置位 flags；坐标/角度只在超过量化死区时更新，带外与低优先级实体的死区可沿用 v1 的 0.25/1.5/16 单位并取整到 Q4 倍数以避免抖动。
- 相机：非绝对时只发变化轴（沿用 v1 "120ms lerp 计时器只在收到字段时重置"的约定，不发的轴保持静止）；配合 v1 的 `camera_delta` 语义即可。
- 相机/视野/角色自身使用 `absolute` 或 `is_new`，避免依赖客户端历史状态。
- 执行 `snap_transform` 命令（83）仍通过 commands 尾部下发；收到后客户端重同步使用绝对帧。
- 帧大小控制：若 body 过大，可拆成多帧（每帧带自己的 flags），客户端按序应用。

## 7. 客户端实现位置

- `client/wire/protocol_v2.hpp`：opcode 常量、`build_client_protocol_request`、`parse_protocol_ack`。
- `client/world/snapshot_v2.hpp`：`decode_world_snapshot_v2`（结构解码）、`apply_world_snapshot_v2`（应用到 `EntityStore`）、量化与 zigzag 工具。
- `client/world/components.hpp`：`ViewComponent` 的相机 Q4 累加器与 `split_handles`、`PlayerComponent::flower_skin`（v1 field 7）以及 v1/v2 共用的字段安装器。
- 测试：`client/world/snapshot_v2_native_test.cpp`（101 项检查）覆盖量化、新实体、差分+角度环绕、绝对变换、view 块、命令尾部、各拒绝路径、v1 字段 7/48 回归与记录大小对照。

## 8. 验证计划

1. 原生单测：`node tools/client/native-test.mjs`（本机 g++）。
2. 服务端实现后：用隔离服端双跑 v1/v2（同一 tick 快照分别编码），用本解码器比对实体表逐句柄逐字段一致。
3. 录像回放差分：`tools/recording/protocol` 解码旧录像，模拟编码 v2 后再解码，校验状态一致。
4. 浏览器：原 `client.js` + 新 wasm，校验画面与 v1 一致（不新增画面）。

# 客户端 WASM 结构清册

`tools/client/inventory.py` 对冻结的原客户端 `client.wasm` 做只读结构清册：不实例化、不执行、不访问网络，只解析二进制。它是客户端源码重建流程的第一步（身份冻结与静态清册），输出可直接作为后续函数恢复、调用关系分析和差分夹具的稳定键来源。

## 用法

```sh
# 写出全部清册（默认输出到 reports/local/client/inventory）
npm run inventory:client

# 只做一致性校验，不写文件
python3 tools/client/inventory.py --check

# 指定快照与输出目录
python3 tools/client/inventory.py --snapshot reference/52618cae --out build/client/inventory

# 测试（含冻结快照计数断言）
npm run test:client-inventory
```

工具只支持当前冻结快照的默认路径；换版本时必须用 `--snapshot` 显式指定，并重新确认计数。

## 输出

| 文件 | 内容 |
| --- | --- |
| `summary.json` | 身份（build、wasm/js 的 SHA-256 与大小）、段表、各类计数、指令/调用/内存访问等总量、不支持项、限制说明 |
| `types.json` | 类型索引 → 参数/返回类型（WebAssembly 值类型） |
| `imports.json` | 导入表（模块、名称、种类、类型索引或 limits） |
| `exports.json` | 导出表（名称、种类、索引） |
| `functions.json` | 每个内部函数：类型索引、签名、文件偏移区间、局部变量、指令数、基本块数、直接调用点（含目标函数索引与文件偏移）、间接调用点（类型索引/表索引）、内存访问（op/align/memOffset）、全局访问、常量、`br_table`、`ref.func`、`unreachable` 陷阱点 |
| `table.json` | 声明的表（funcref，min/max）与元素段初始化槽位（槽位 → 函数索引） |
| `data.json` | 数据段（内存偏移、文件偏移、大小、SHA-256） |
| `callgraph.json` | 直接调用边、间接调用点、按被调函数索引聚合的调用者表、函数导出名 |

所有键使用二进制自身的函数索引（导入函数 0..361，内部函数 362..7933）；不发明任何名字。文件偏移均为 `client.wasm` 内的绝对偏移，可作为稳定证据键。

## 当前冻结版实测（52618caec8c835bda88ce34c17aa6214ef3f7f84）

- wasm：10,085,026 字节，SHA-256 `049ab99c570f9209b7b4ebfdd3f772c05751bebf1ab0fb78618e40c376262f42`
- 类型 182，导入 362（全部为函数），内部函数 7,572，导出 49
- 表 18,302 槽（funcref，min=max=18302），元素初始化 18,301 项
- 数据段 5,669
- 指令 2,373,772；直接调用 53,640；间接调用点 8,269；内存访问 398,568；常量 386,018；`unreachable` 1,014；基本块 76,023
- 解码不支持项：0

这些计数与 `wasm-objdump -h`/WABT 1.0.42 的独立复核一致（例如间接调用点 8,269、表初始化 18,301）。测试文件 `tests/client_inventory_test.py` 对冻结快照断言这些计数，并用一个合成 wasm 覆盖函数调用、常量与确定性输出。

## 限制

- 只做静态结构；列出的函数、分支或字段不证明运行期可达或会被消费。
- 不解析 JS 宿主、不建立 `call_indirect` 的具体目标集合；这些属于后续清册（调用图目标分析、`host`/`wire`/`visual` 清册）。
- GC/尾调用扩展只报告为不支持，不猜测其立即数布局。
- 大体积文件（`functions.json` 等）写入 `reports/local/`，不入库。

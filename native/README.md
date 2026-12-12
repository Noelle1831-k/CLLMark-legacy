# CLLMark Native 1.1 · 盲提取源码水印

独立的 Linux C++20 实现，不改旧论文的规则、检测器、数据或固定基线。运行时使用 C 版 Tree-sitter、四种语法和 OpenSSL；不调用 Python，也不启动语言模型。旧水印和新帧不互通。提取不需要原文、预期消息、嵌入清单或原始文件数。

**先看 [实测结果与限制](RESULTS.md)。** 稳定地恢复分散噪声、少改代码、提高载荷是不同目标。新方法不插入零宽字符、注释、死代码或重命名，仍可能留下肉眼可见的括号、引号或空格变化。没有把“能解析”“可逆”当成“通过功能用例”。

## 快速开始

从本目录运行。依赖 GNU Make、GCC/G++ 11 或更新、Linux/glibc 的 `renameat2`、OpenSSL 开发包、curl、tar、sha256sum；审计工具另用 OpenMP。第一次构建从 GitHub 下载固定版本并校验 `archives.sha256`；离线可预置同名压缩包到 `build/`。不需要初始化旧仓库的私有子模块。

```sh
make -j4 test build/audit build/readback build/sync-audit
umask 077
openssl rand 32 > owner.key
printf 'registry-id-0042' > payload.bin
bin=./build/cllmark
$bin capacity /path/to/src --key owner.key --context release-42
$bin embed /path/to/src --out /path/to/marked --key owner.key \
  --context release-42 --payload payload.bin --check /absolute/path/to/trusted-test
$bin extract /path/to/marked --key owner.key --context release-42 > recovered.bin
cmp payload.bin recovered.bin
```

- `SRC` 是只读目录。递归处理 `.c .cpp .py .js`，其余文件原样复制。只传干净的待发布目录，不要把密钥、载荷、`.git`、依赖、生成物、测试答案或其他保密文件放在里面。拒绝符号链接和特殊文件。输出父目录须已存在，目标必须是输入目录外的新目录。
- `--check` 可选。它在水印副本的独立临时目录里运行你指定的无参数可执行文件，以其退出状态判断用例是否通过。**测试不通过就不发布**；测试产生的文件不会进入发布目录。它继承当前进程权限，不是沙盒；不可信项目必须在隔离环境测试。未传该参数只做编码回读与编辑检查，不代表通过功能测试。
- 密钥为独立随机二进制文件（16–4096 字节），不是 GitHub 凭证。建议为每次发布设置唯一的 `--context`，相同的密钥、上下文、`--style`、`--stripes`、`--parity-stripes` 和包预算用于提取。载荷可含 NUL。认证标签不提供加密、作者身份或源码完整性证明；可复制完整有效水印，密钥泄漏可伪造。
- `extract` 只向标准输出写原始字节。退出码 0 成功，1 未检出可信消息，2 参数、测试、同步或 I/O 错误，3 容量或编辑预算不足。不要把失败当成空消息。

## 选通道

| 参数 | 主要用途 | 代价 |
| --- | --- | --- |
| `--mode auto`（默认） | 能放下时依次优先 voyager、bch、rs。解码逐个验证 | 不是按攻击预测的最优选择 |
| `--mode voyager` | 文件局部交织、卷积内码与跨文件 RS；混合干扰 | 每个 RS 点用 16 个位置，短程序常放不下 |
| `--mode bch` | 稳定顺序下的散布翻转、连续突发 | 跨文件重排、插入和大范围删除很困难 |
| `--mode rs` | 低改动与文件丢失；配合 `--packets 40` 可限制每条带包数 | 小比例随机翻转也可能破坏许多包 |
| `--style subtle` | 普通引号与复合表达式分组 | 位置少，可能拒绝嵌入 |
| `--style syntax`（默认） | 另含部分原子表达式分组 | 可能产生 `x = (0)` 这类不自然的形式 |
| `--style stable` | 减少 C、C++、JS 折行导致的位置变动；推荐配合 `extract --repair-sync` | 括号等改动仍可见；Python 沿用单行限制 |
| `--style dense` | 另含部分列表逗号后的空格 | 更易被格式化清除 |

- `--max-edits N` 是改动载体数硬上限，不是字符或行数。`--mode rs --packets N` 优先把前 N 个包分到不同文件；只在显式 rs 模式有效，提取必须传相同上限。删除时可能补入未嵌入包，额外消耗纠错余量。先 `capacity` 再试嵌入。大项目低改动示例：`--style subtle --mode rs --packets 40 --max-edits 120`（提取省略 `--max-edits`）。
- `--repair-sync` 仅用于提取，可用于 `auto`、`bch` 或 `voyager`，不需要原始长度。BCH 支持一处连续增删 1–4 个载体并伴随少量翻转，或两处分离的单载体增删；Voyager 额外尝试恢复单点增删或丢弃整体失步的文件。按需开启，特别是**未检出时更慢**。与 `--repair-file` 可以同时使用。
- `--repair-file` 在普通解码失败后额外尝试补回一个文件的 BCH 位缺口。最多 64 个非空剩余文件、缺失 1–128 位、总码长不超过 2047。搜索只试文件边界，不承诺任意删除可逆。
- `--stripes N --parity-stripes P`：单帧默认 N=1；多帧取 `2 ≤ N ≤ 64`、`1 ≤ P < N`，默认 P=1。按每个文件的相对位置切片；每片有独立密钥、8 字节消息摘要及 2 字节总长度。只要任意 N−P 片独立通过认证、其余片为擦除，就能恢复；摘要冲突直接拒绝。单帧 RS 净上限 243 字节；多帧理论上限 `(N−P) × 233` 字节，**实际以最小切片容量为准**。`capacity` 不扣编辑上限，也不承诺通过功能测试。1.0 的默认风格、帧和单校验条带格式保持不变。

示例：准备经过格式化的项目时优先试 `--style stable`；大项目需要容忍两条带失效时，可以牺牲部分容量：

```sh
$bin extract /path/to/formatted --style stable --key owner.key --context release-42 --repair-sync > restored.bin
# 上面的原始副本需在嵌入时也指定 --style stable。多条带示例如下（Bash）。
args=(--mode rs --stripes 5 --parity-stripes 2 --key owner.key --context bundle-7)
$bin capacity /path/to/src "${args[@]}"
$bin embed /path/to/src "${args[@]}" --payload payload.bin --out /path/to/bundle --check /absolute/path/to/trusted-test
$bin extract /path/to/bundle "${args[@]}" | cmp - payload.bin
```

## 编码与失败边界

1. `carriers.cpp` 按语法树选取二元候选位置，跳过解析失败文件、部分宏、模板字符串、C++ 裸变量返回等敏感位置。重写后重新解析，逐位检查种类、目标比特以及逆向编辑能否精确还原字节。最后独立提取，失败不发布。源码反射、宏、插桩、格式约束或语言边角仍可观察到变化。
2. `codec.cpp` 在 GF(256)（本原多项式 `0x11d`）用非系统式广义 Reed–Solomon 求值。每个文件的相对路径经 HMAC 派生独立起点和奇步长。冲突坐标取严格多数，否则擦除，重复点不重复计容量。Gao 型有理重构枚举候选，再校验实际距离和截短的 8 字节 HMAC-SHA-256。对固定 `n` 个不同坐标、`k` 个系数，`2e+s ≤ n−k` 是唯一译码条件，`e` 是错误点、`s` 是擦除点，并非源代码编辑次数。
3. `trellis.cpp` 用 K=7、码率 1/2、八进制 `(171,133)` 的卷积码。每个文件独立咬尾，既省终止位又隔离文件缺失。密钥驱动 Fisher–Yates 交织及掩码。先求无约束路径；若首尾不一致，遍历 64 个闭合状态做精确硬判决 Viterbi。外码失败后，按重编码残差排序，逐步擦除最多 16 个可疑符号并重试。这是可靠度启发式，不是假定获得物理信道的软信息。
4. RS 的最高次系数保证非零，次数表示长度。常数项作为 256 种等价编码的自由度。卷积通道按 16 位周期聚合代价后选最低代价偏移；稀疏通道对每包 8–64 个载体做 256 状态动态规划，求指定矩阵综合所需的最小加权修改，再全局选偏移。最小性只对给定代价、包划分和候选集成立，不能推出对人不可见。
5. `binary.cpp` 是缩短本原二元 BCH，码长上限 2047，设计纠错数 `ceil(n/20)`，生成多项式由共轭根闭包构造。Berlekamp–Massey、Chien 搜索、重新编码与认证联合判决。突发重试用交错的半重叠擦除窗口，校验矩阵列是 `x^i mod g(x)`，解二元线性方程；秩不足即放弃该窗口。其余未用系统位保留原风格。

6. 对一处长度为 L 的增删，尝试未知码长与增删方向。若猜测位置与真实位置偏差为 d，跳过多出来的一段最多导致 d 个替换；若要补回 L 位，则全零、全一两种补法至少一种在补入位置最多错 `floor(L/2)` 位。置换和固定掩码不改变汉明距离。令 `t=ceil(n/20)`，缺失时 `R=floor(t/3)−floor(L/2)`，多出时 `R=floor(t/3)`，每隔 `2R+1` 个位置尝试一次即可覆盖各位置，给其他独立翻转留下 `t−floor(t/3)` 的预算。这里的界针对**同一条 BCH 载体序列**，不适用于任意源码修改、条带切分漂移或重排。综合计算用 `S(2j)=S(j)²`，只直接求奇数次项。
7. 两处分离的单点增删会产生三段不同偏移。固定两次偏移方向后，将二元校验矩阵与观测的乘积分解为两份前缀异或，第一处的综合填入哈希表，第二处按位置顺序查找抵消项，而不是对所有位置对重新译码。相同综合只保留一个前缀代表；此分支不承诺同时纠正其他翻转。Voyager 则依重编码残差率，分别尝试将最多 8 个可疑文件中的**一个**整体视为擦除。若剩余文件不足，利用咬尾码的循环校验式 `A·g₁ + B·g₀ = 0` 滑动单点缺口；每步至多改动两个编码位的校验贡献，只对零综合候选运行 Viterbi，并更新该文件的外码投票。所有重试都须通过原认证，不靠已知载荷挑选答案。
8. 多条带外码用 GF(256) 上的系统式 Cauchy 矩阵：令 `K=N−P`，前 K 行为单位阵；行 `i≥K`、列 `j<K` 的元素为 `(K XOR j)/(i XOR j)`，除法在域中进行。行列索引互异，校验子矩阵的任意方形子式非零；第一校验行恰为全 1，兼容原异或格式。只对未通过认证的数据行做消元，整列共用消元步骤，最后还要复核整包摘要。P 指**无法认证的片数**，不等于能删除 P 个文件。

这里借鉴的是[深空级联码的内外码结构](https://ntrs.nasa.gov/citations/19880049077)与[光盘分块和交织思想](https://ecma-international.org/publications-and-standards/standards/ecma-267/)，不是 Voyager、CD CIRC 或 DVD 物理帧的兼容实现。任何只靠可选语法风格的盲水印，都无法保证在所有候选被统一规范化后找回消息。

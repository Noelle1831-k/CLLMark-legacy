# Native 1.0 实验记录 · 2026-12-13

Linux x86-64 / GCC 11.4；只使用 CPU。`dataset_project` 固定到 `4ba8cca37d98e269595bed31315bae9ce43c9678`，`dataset` 固定到 `be711c64961ddb7ff5fe123d53186782db704d71`。不分发私有源码、测试内容或每条私有记录。构建和算法源摘要（`LC_ALL=C; export LC_ALL; sha256sum *.cpp *.hpp Makefile archives.sha256 fetch.sh | sha256sum`）为 `41fc88d5dcebf3bb22b18a72f29135ddecf3f17d6566a695f9c3c05fa50e75ee`。

## 盲提取与信道

按任务 ID 确定随机净载荷；认证、纠错和条带开销不算入净载荷。公开实验密钥只用于复现。每个被标记样本均在重写、重新解析后独立提取并逐字节核对。覆盖分母不排除语法不完整、位置不足或原测试失败的程序。表内其他成功数的分母均为该行的**已嵌入数**，不把未嵌入计入恢复。各配置无运行框架错误，所有原文检测和已标记样本的错误密钥检测均未检出；这不是总体误报率为零的证明。

| 数据 / 模式 / 风格 / 净字节 | 已嵌入 / 总数 | 删最多载体文件 | 连续反转 10% | 随机反转 5% | 随机反转 10% | 平均修改位置 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 项目 auto syntax 4 | 3314 / 4004 | 2589 | 3079 | 3130 | 649 | 118.46 |
| 项目 rs syntax 4 | 3312 / 4004 | 2916 | 2476 | 7 | 0 | 49.47 |
| 项目 rs subtle 4 | 1352 / 4004 | 1035 | 1003 | 4 | 0 | 53.75 |
| 项目 voyager dense 4 | 2280 / 4004 | 2023 | 2135 | 2278 | 1783 | 189.21 |
| 项目 auto dense 16 | 2744 / 4004 | 1292 | 2041 | 2103 | 220 | 191.23 |
| 解答单文件 auto syntax 4 | 6266 / 15311 | 0 | 4337 | 2977 | 111 | 73.73 |
| 解答分组 auto syntax 4 | 896 / 961 | 875 | 888 | 893 | 755 | 842.99 |

- 项目包含 `projects` 的 501 项（含样例）和 `projects_model_b` 的 500 项，各含四种语言。默认覆盖 Python 1000、JS 996、C 874、C++ 444，各自分母 1001。默认已标记的 3314 项里，1061 项使用 voyager、2068 项使用 bch、185 项使用 rs。**不是全部都用卷积码**。同一数据的不同切片/配置不能当成独立样本相加。
- 解答只取 `solutions` 的 `ref` 以及 `gen_v3`、`generated`、`gen_flash` 的 `sol` 文件，支持四种后缀；其他目录不是本次清单。分组按来源和语言排序，每 16 个一组，保留末组。这衡量同一消息分布于多份源码的结果，不能当作单份恢复率。
- 在重新解析的载体向量上，分别移除位置数最多的文件（启用 `--repair-file`）、连续反转 `floor(n/10)` 个位置、无放回反转 `floor(n/20)` 或 `floor(n/10)` 个位置。每个任务每种干扰一次，未把载体反转当成任意源码重写。这些数据也用于开发调参，不是留出集或抗主动攻击的保证。
- 默认项目通道消融：未加缺口搜索、突发擦除和可靠度重试时，删文件、突发、5% 随机分别为 **813、563、3120**；仅加 BCH 缺口与窗口恢复为 **2589、2631、3120**；再加 Viterbi 残差引导的 RS 擦除重试为 **2589、3079、3130**。编码后的项目保持不变。
- 实际格式化：对默认水印的 C、C++、JS 执行 clang-format 15.0.0（LLVM 风格），再从文件独立提取，分别恢复 581/874、287/444、579/996，总计 **1447/2314**。未格式化的 Python 不计入。将所有候选强制归零时各配置恢复均为 0。说明代码格式化/规范化仍是主要弱点。
- 默认项目修改 392573 / 988334 个候选位置；rs syntax 修改 163854 / 987982。修改数不是字符数，也不是人的感知概率；未进行人类盲评。

## 用例结果（独立于提取）

**项目集**：使用数据集原版 `infra/smoke_runner.py`，相同环境下用非特权用户分别执行原件和水印副本。完整 83020 个判定中 1 个变化。只统计已标记的 3314 项时，68811 个用例由 **68588 AC 变为 68587 AC**；完全通过的项目从 3298 变为 3297。未标记的 690 项不作为功能保持证据。

唯一变化为 `projects_model_b/p451_budgetoptimizerlite/js` 的 `19_stress_scale`（AC → WA，输出末段缺失）。用原测试器分别追加 6 次全部 20 项用例，原件 5/6 全过，水印副本 6/6 全过；原件也在同一个压力用例出现截断。保留首轮失败，不据复跑声称 100% 等价。

**真实仓库**：取 `../benchmarks/real_repos.json` 的固定版本，在测试文件之外嵌入 16 字节、盲读回后运行原测试套件。范围见 `real.sh`，仅处理支持的源文件，不含 `.h`。这些是独立的原生实验，不是 legacy 规则测试。

| 仓库 | 模式 / 风格 | 修改位置 | 原测试 |
| --- | --- | ---: | --- |
| NetworkX 3.4.2 | voyager subtle | 4265 | 5492 通过，59 跳过 |
| mathjs 13.2.0 | voyager subtle | 3669 | 5172 通过 |
| zstd 1.5.6 | voyager syntax | 203 | `make check` 通过；subtle 容量不足 |
| Cppcheck 2.16.0 | voyager subtle | 242 | 4814 项，0 失败 |
| NetworkX 3.4.2 | rs subtle，`--packets 40` | 73 | 5492 通过，59 跳过 |
| NetworkX 3.4.2 | rs syntax，`--stripes 5`，**512 字节** | 3232 | 5492 通过，59 跳过 |

低改动例子只改了 73/10599 个候选位置，并非同时达到最大噪声容限。512 字节例子使用确定性伪随机二进制输入，提取后 `cmp` 一致。以上测试不能证明所有输入下语义等价。

## 复现

在 `native/` 下设置数据根路径，选择 CPU 配额内的 OpenMP 并发。仅使用可信、只读、无链接的数据树和全新的输出目录。`audit` 不执行样本，带最后一个参数才会创建测试副本；原仓库的外部测试器另外运行。`GROUP=0` 处理项目，1 处理单份解答，其余正数为分组大小。

```sh
make -j4 test build/audit build/readback
export OMP_NUM_THREADS=4
build/audit "$PROJECTS" 0 auto syntax 4 ./marked-projects > project.tsv
build/audit "$SOLUTIONS" 1 auto syntax 4 ./judge-input > single.tsv
build/audit "$SOLUTIONS" 16 auto syntax 4 > grouped.tsv
awk -f summarize.awk project.tsv
build/readback ./marked-projects <project.tsv > recovered.tsv
bash real.sh
```

`build/readback` 专用于默认项目实验（auto syntax 4），可替换成格式化后的项目目录。每行含任务 ID 与是否精确匹配。按表中列替换模式、风格、净字节，可复跑其余信道。无分组的解答暂存目录分别是 `judge-input/before` 和 `judge-input/after`；保留原始相对路径作为嵌入时的寻址名称，判题暂存路径不是提取路径。

在隔离环境使用两个数据集**原有**的测试器（不是水印引擎的依赖）：项目按 `projects`、`projects_model_b` 两组调用 `infra/smoke_runner.py --root GROUP_DIR --out REPORT_ROOT/GROUP --all-langs --workers 16 --fail-under 0`，解答分别调用 `judge/run_suite.py --submissions DIR --out OUT --jobs 8 --inner-jobs 1` 并保存完整标准输出。比较命令如下，出现退化时退出非零：

```sh
bash project-verdicts.sh project.tsv "$CLEAN_REPORT_ROOT" "$MARKED_REPORT_ROOT"
awk -f solution-verdicts.awk before.log after.log
```

## 工程回归与旧基线

原生 `make test` 含 25864 个断言及 CLI 测试；另以 ASan/UBSan 执行原生 C++ 测试。包含穷举最短咬尾 trellis、RS 唯一译码半径、BCH 变域长度、动态规划最优性、四语言往返、预算拒绝与测试失败不发布。独立空目录从校验过的压缩包构建通过。

仓库根的 `make lint`、`make test`（102 项）、`make smoke`（50/50）、`make repo-instant` 和 `make repo-check`（`20261212T184715Z`，57/57 变体）是**旧版**回归，不测原生通道。完整旧版 `make benchmark` 的 run ID 是 `20261212T192955561676Z_cac4029c_7580a2be`，源码摘要 `7580a2beb75189b639d2d2339b5a791ec01fd4fc00e9493e8ce1b329e71171ea`。10810/10810 行完成，**固定门禁未通过**：数据、评估协议与环境指纹均不同，报告不可比；没有提升或替换基线。旧版用已知消息匹配，不能据此与本版盲提取做直接优劣比较。

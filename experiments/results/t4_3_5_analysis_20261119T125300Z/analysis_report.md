# T4.3.5 迁移决策收益、成本与机制分析

输入：`/root/workspace/Health-EC-workspace/Health-EC/experiments/results/t4_3_4_world_campaign_20261031T143500Z`。完整分析1350个test世界、26100运行、261亿请求；13740 validation指标完成来源和原统计一致性核对。
固定candidate1/W8/ρ2和D参照d2_a010_budgeted。四个validation候选均不eligible；原179项test通过129项、失败50项。原研究资格保持false，分析完成不等于方法通过。
失败分类：nonregression=28；native_exposure=3；native_exposure_over_legacy=3；high_budget_recall=2；safety=9；native_P99=4；source_F_increment=1。完整检查与数值见selection_gate_verification.json。

## 收益与实际成本

| native / mid | 新方法召回 | 新/legacy/D净暴露收益 | 新方法payload KiB | 新相对D post P99变化：中位数；均值95%CI |
|---|---:|---:|---:|---:|
| realistic_2pct | 22.47% | 33.42%/42.41%/50.76% | 344.0 | -0.00%；[-0.01%, 0.01%] |
| overlap_4pct | 26.44% | 38.97%/42.77%/49.90% | 824.0 | -3.48%；[-3.48%, -3.19%] |
| stress_20pct | 5.65% | 7.84%/30.59%/35.81% | 864.0 | 10.25%；[10.06%, 10.43%] |

![成本与收益](native_cost_curves.png)

固定召回、访问加权覆盖、净暴露与P99是不同指标。payload为单端，双端I/O=2×payload，parity/decode独立计量。迁移I/O未反馈读延迟，不能解释为真实复制竞争或线上P99证据。全部控制/预算见seed_metrics.csv。Pareto依据实际观测中位数、逐目标判断，不作等成本插值。

## 匹配消融与预算

| 场景 / native | 消融对照 | 新方法减消融的净暴露：中位数；均值95%CI | post P99相对变化中位数 |
|---|---|---:|---:|
| realistic_2pct | window3 | -4.07%；[-5.42%, -3.31%] | -0.02% |
| realistic_2pct | stripe_clear | 0.00%；[0.00%, 0.00%] | 0.00% |
| realistic_2pct | no_recent_guard | 0.00%；[0.00%, 0.00%] | 0.00% |
| realistic_2pct | target_mean | 7.27%；[6.01%, 8.02%] | -0.06% |
| realistic_2pct | highest_H_target | 1.18%；[0.54%, 2.70%] | -0.02% |
| realistic_2pct | history_volume_rank | 0.12%；[-0.39%, 0.81%] | 0.00% |
| realistic_2pct | single_only | 0.00%；[0.00%, 0.00%] | 0.00% |
| realistic_2pct | old_D_gate | -6.18%；[-7.85%, -5.66%] | 0.00% |
| realistic_2pct | ungated_source | -18.76%；[-19.58%, -18.04%] | 0.06% |
| realistic_2pct | fixed_tail30 | 21.92%；[21.53%, 22.99%] | -0.11% |
| overlap_4pct | window3 | -1.29%；[-1.73%, -0.54%] | -0.55% |
| overlap_4pct | stripe_clear | 0.00%；[-0.00%, 0.00%] | 0.00% |
| overlap_4pct | no_recent_guard | 0.00%；[0.00%, 0.01%] | 0.00% |
| overlap_4pct | target_mean | 0.79%；[0.63%, 1.06%] | -0.01% |
| overlap_4pct | highest_H_target | 0.16%；[0.19%, 0.59%] | -0.00% |
| overlap_4pct | history_volume_rank | 0.01%；[-0.31%, 0.12%] | 0.06% |
| overlap_4pct | single_only | 0.00%；[0.00%, 0.00%] | 0.00% |
| overlap_4pct | old_D_gate | 9.36%；[8.75%, 10.28%] | -3.95% |
| overlap_4pct | ungated_source | 3.10%；[2.56%, 3.50%] | -0.15% |
| overlap_4pct | fixed_tail30 | 2.99%；[2.47%, 3.28%] | -0.98% |
| stress_20pct | window3 | 0.16%；[-0.17%, 0.17%] | -0.06% |
| stress_20pct | stripe_clear | 0.01%；[-0.21%, 0.28%] | 0.00% |
| stress_20pct | no_recent_guard | 0.00%；[-0.12%, -0.05%] | 0.01% |
| stress_20pct | target_mean | -0.00%；[-0.09%, 0.30%] | 0.00% |
| stress_20pct | highest_H_target | 0.42%；[0.27%, 0.80%] | -0.05% |
| stress_20pct | history_volume_rank | -0.15%；[-0.21%, 0.40%] | 0.01% |
| stress_20pct | single_only | 0.49%；[0.47%, 1.02%] | -0.13% |
| stress_20pct | old_D_gate | 4.02%；[3.81%, 4.49%] | -1.03% |
| stress_20pct | ungated_source | -4.19%；[-4.56%, -3.81%] | 1.03% |
| stress_20pct | fixed_tail30 | -14.86%；[-14.84%, -13.94%] | 7.43% |

十消融在native/history_drift/mixed_adverse全部九单元的配对区间，以及54个相邻预算比较见paired_comparisons.csv。区间为事后诊断，未作多重比较校正；每项包含策略间布局和观测反馈，不是静态单变量的动作因果效应。

## 动作质量、漏迁与历史支持

| 场景 / 控制 / mid | 访问加权TP覆盖中位数 | 预算使用中位数 | FP/成功shards合计 | 健康源/恢复源/非健康目标 |
|---|---:|---:|---:|---:|
| overlap_4pct/benign_drift | N/A | 0.00% | 0/0 | 0/0/0 |
| overlap_4pct/correlated | 56.42% | 73.05% | 235/8874 | 235/0/0 |
| overlap_4pct/healthy | N/A | 0.00% | 0/0 | 0/0/0 |
| overlap_4pct/history_drift | 58.77% | 84.96% | 0/10549 | 0/0/0 |
| overlap_4pct/hotspot_shift | 50.98% | 84.38% | 0/10697 | 0/0/0 |
| overlap_4pct/mixed_adverse | 50.15% | 57.81% | 335/7434 | 335/0/0 |
| overlap_4pct/native | 59.77% | 80.47% | 0/9912 | 0/0/0 |
| overlap_4pct/target_degrades | 17.38% | 86.33% | 0/10760 | 0/0/0 |
| overlap_4pct/transient | N/A | 0.00% | 4/4 | 4/0/0 |
| realistic_2pct/benign_drift | N/A | 0.00% | 0/0 | 0/0/0 |
| realistic_2pct/correlated | 45.80% | 9.57% | 0/1295 | 0/0/0 |
| realistic_2pct/healthy | N/A | 0.00% | 0/0 | 0/0/0 |
| realistic_2pct/history_drift | 39.16% | 8.20% | 0/1100 | 0/0/0 |
| realistic_2pct/hotspot_shift | 48.13% | 38.28% | 0/4936 | 0/0/0 |
| realistic_2pct/mixed_adverse | 30.99% | 4.69% | 0/627 | 0/0/0 |
| realistic_2pct/native | 53.07% | 33.59% | 0/4293 | 0/0/0 |
| realistic_2pct/target_degrades | 9.74% | 58.40% | 0/7447 | 0/0/0 |
| realistic_2pct/transient | N/A | 0.00% | 0/0 | 0/0/0 |
| stress_20pct/benign_drift | N/A | 0.00% | 0/0 | 0/0/0 |
| stress_20pct/correlated | 1.47% | 40.62% | 0/5116 | 0/0/0 |
| stress_20pct/healthy | N/A | 0.00% | 0/0 | 0/0/0 |
| stress_20pct/history_drift | 1.01% | 39.45% | 0/4986 | 0/0/0 |
| stress_20pct/hotspot_shift | 10.78% | 84.38% | 0/10759 | 0/0/0 |
| stress_20pct/mixed_adverse | 1.65% | 25.59% | 0/3207 | 0/0/0 |
| stress_20pct/native | 14.09% | 84.38% | 0/10761 | 0/0/0 |
| stress_20pct/target_degrades | 8.66% | 92.97% | 0/11878 | 0/0/0 |
| stress_20pct/transient | N/A | 0.00% | 0/0 | 0/0/0 |

![误迁移矩阵](safety_controls.png)

![热度与召回](hotness_recall.png)

FN分解在同一决策bin联合检查：仍在初始正类source、usable F、该成员generation匹配历史、冷却、可观测且满足H/F的合法单目标；搬离但未qualifying优先单列。现代成员自己的迁移重置自身历史，stripe_clear和legacy才整条带清空。最后一层尚未检查近期比值/趋势、全部组件观测、联合目标、合成收益、排名或预算，不能称完整可行动机会。decisions原counter按原单位保留，不能直接用作互斥FN原因。
全部预算/控制FN、源/目标状态、F确认与未检出段、漂移和恢复的滞后、重复动作见mechanism_summary.json；均只消费已有预测。

## 合成收益与未来轨迹

| 场景 / 控制 / mid | 动作集合数 | 预测访问/后续至多3bin访问合计 | 正预测但后续轨迹负/有后续访问的组 | 两模式mean差绝对值合计 |
|---|---:|---:|---:|---:|
| overlap_4pct/benign_drift | 0 | 0.000/0 | 0/0 | 0.000 |
| overlap_4pct/correlated | 8874 | 214458.475/209969 | 27/8007 | 32040.603 |
| overlap_4pct/healthy | 0 | 0.000/0 | 0/0 | 0.000 |
| overlap_4pct/history_drift | 10549 | 106345.480/99217 | 9/9363 | 36399.915 |
| overlap_4pct/hotspot_shift | 10697 | 109751.559/116671 | 39/9724 | 57504.564 |
| overlap_4pct/mixed_adverse | 7427 | 210731.822/207451 | 15/6788 | 30098.338 |
| overlap_4pct/native | 9912 | 107321.336/100864 | 39/8862 | 53589.139 |
| overlap_4pct/target_degrades | 9832 | 117812.250/111468 | 61/8792 | 60120.553 |
| overlap_4pct/transient | 4 | 8.286/7 | 1/3 | 15.741 |
| realistic_2pct/benign_drift | 0 | 0.000/0 | 0/0 | 0.000 |
| realistic_2pct/correlated | 1295 | 39251.293/40159 | 56/1247 | 1801.713 |
| realistic_2pct/healthy | 0 | 0.000/0 | 0/0 | 0.000 |
| realistic_2pct/history_drift | 1100 | 32593.741/33126 | 56/1070 | 937.813 |
| realistic_2pct/hotspot_shift | 4936 | 52060.591/53736 | 514/4266 | 14769.098 |
| realistic_2pct/mixed_adverse | 627 | 24471.301/25203 | 9/605 | 854.627 |
| realistic_2pct/native | 4293 | 48949.103/47319 | 363/3715 | 13590.077 |
| realistic_2pct/target_degrades | 6215 | 62847.853/59070 | 360/5248 | 36291.209 |
| realistic_2pct/transient | 0 | 0.000/0 | 0/0 | 0.000 |
| stress_20pct/benign_drift | 0 | 0.000/0 | 0/0 | 0.000 |
| stress_20pct/correlated | 4296 | 17463.261/12776 | 31/2642 | 75990.839 |
| stress_20pct/healthy | 0 | 0.000/0 | 0/0 | 0.000 |
| stress_20pct/history_drift | 4322 | 10582.870/5952 | 36/2707 | 76160.401 |
| stress_20pct/hotspot_shift | 9257 | 93550.438/78870 | 186/7376 | 103878.031 |
| stress_20pct/mixed_adverse | 2867 | 18895.622/16257 | 23/1865 | 48330.395 |
| stress_20pct/native | 9298 | 99152.502/82413 | 204/7491 | 103056.033 |
| stress_20pct/target_degrades | 9997 | 100053.322/83230 | 203/7943 | 117533.924 |
| stress_20pct/transient | 0 | 0.000/0 | 0/0 | 0.000 |

现代mean/excess gain是每请求量，legacy历史gain才除以support。forecast与实际未来访问只作校准诊断；窗口始于下一bin，至多3bin并截断于同stripe下次动作边界，可能短于原预测视野。额外汇总至下一动作边界的no_migration/D配对轨迹。联合集合不拆给成员；策略轨迹差包含先前布局/读路径，不能识别某次动作的边际因果收益。零动作seed显式计0，无未来请求保留缺失，不通过删除这些seed美化中位数。
所有50-seed诊断区间在diagnostic_intervals.csv；逐bin轨迹在mean_bin_trajectories.csv。逐bin P99的seed均值不是合并请求的global P99。

## 下一步可证伪问题

1. 将成员历史与整条带清空、window3消融的收益差及FN历史不足比例联合检查：长历史是否扩大可行动覆盖，还是仅保留失配的旧支持。下一独立机制实验固定相同过去，只改变未来热点/退化余期。
2. 用no_recent_guard、old_D_gate和ungated_source的成对效果及恢复源误迁移判断近期准入的安全/及时性代价；不能据本test重选ρ或修改F。需要在新协议中隔离相同F下的恢复/短段/共同退化。
3. 用target_mean、highest_H_target和两模式分歧/正预测负轨迹提出目标尾部与相关性失配假设。需要同过去、不同分量相关性及固定动作对照，才能区分估计误差和策略反馈。
4. 用history_volume_rank、single_only和54个预算差检查预测热度/联合容纳/预算竞争。若增加字节未改善P99，应检验收益估计与时机，不能将扩预算作为问题已经解决。
5. 若上述机制在新证据中成立，再独立加入copy持续时间、foreground竞争、queueing和目标容量；当前字节记账无法验证真实I/O代价。
这些为后续研究假设，并非唯一已识别原因或弱结果收尾决定；不自动启动新实验或T4.4。

## 来源与覆盖边界

analysis_completion.json绑定新源码/依赖/输入、1350世界回执和报告。完整test请求及消费的诊断流核对物理/逻辑SHA256，共同stripe、phase分位数、机会/动作GT/净暴露独立重算；validation只核对签名指标和原统计。原完整候选流、F数值/FNV/policy事件细节及342组件终审由原签名审计承接，本次不冒称再次独立复验。无新预测、模拟、拟合、参数锁或门槛变更。

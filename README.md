# ResilientAI-Net

AI-assisted resilient routing in a simulated computer network (EE-353 Computer Networks).
Authors: Heeba Aamir, Umayrah Masood Malik, Urooj Fatima.

A C++ simulation in ns-3 models a 15-node, 30-link network in which links degrade, fail and can be restored. For each forwarding decision, ns-3 asks a Python controller for the next hop. The controller uses **Q-learning**, assisted by a **Random Forest (RF)** link-risk estimate. **Dijkstra** is the baseline and the fallback.

```
ns-3 (C++)  --- neighbours, delay, loss, queue (JSON, TCP 127.0.0.1:5000) --->  Python controller
            <-- next hop --------------------------------------------------      Q-table + RF v3
            --- delivery feedback ---------------------------------------->      Q-table update
```

RF only influences the choice between actions whose Q-values are within 0.16 of the best one.

## About the project

### Background

A computer network is a set of nodes joined by links. Routing decides which path a packet takes from its source to its destination. Links can become slow, start losing packets or fail completely, and a route that was good a moment ago may then stop working.

Conventional shortest-path routing, such as Dijkstra's algorithm, picks the cheapest path on the network as it currently knows it. When a link fails, the path has to be calculated again. The algorithm itself does not anticipate that a weakening link is about to fail.

### Research question

Can a routing prototype that combines link-risk estimation with learned next-hop selection provide useful routing behaviour under simulated link failures, compared with a Dijkstra baseline?

### Objectives

- Simulate a multi-path network with link degradation, failure and recovery.
- Predict from recent delay readings whether a link is likely to fail.
- Learn which neighbour to forward a packet to, using rewards and penalties.
- Compare the result with Dijkstra on delivery, delay and throughput.

### The network

The network has 15 nodes and 30 bidirectional links in a hierarchical design. There are several paths between the edge and the core, so traffic can go another way when a link fails.

| Layer | Nodes | Role |
|---|---|---|
| Access | 0 to 5 | Each connects to two distribution nodes |
| Distribution | 6 to 9 | Each connects to core nodes |
| Core | 10 to 14 | Partially meshed backbone |

Each link has a data rate of 5 Mbps, a delay of 2 ms and a weight from 1 to 3. The weight is its routing cost, so lower is cheaper. Each node also has an IP stack running the project's own routing protocol.

### Traffic

- **Main flow:** 1024-byte UDP packets from node 0 to node 14, every 0.1 seconds, starting at 2 seconds. The destination echoes them back.
- **Probe traffic:** 256-byte packets across each link every 0.2 seconds, so that links can be measured even when the main flow is not using them. The experiments that set `probePackets=0` turn this off.

### Failure scenario

With the default settings:

| Time (s) | Link 6 to 10 | Link 6 to 11 |
|---|---|---|
| 2 | Delay 5 ms, errors about 3.3% | Normal |
| 3 | Delay 10 ms, errors about 6.7% | Normal |
| 4 | Delay 15 ms, errors 10% | Delay 5 ms, errors about 3.3% |
| 5 | **Fails** | Delay 10 ms, errors about 6.7% |
| 6 | Down | Delay 15 ms, errors 10% |
| 7 | Down | **Fails** |
| 9 and 10 | Restored at 9 s, if recovery is on | Restored at 10 s, if recovery is on |

### How a packet is routed

1. A packet arrives at a node.
2. The node lists its neighbours, leaving out failed links, the link the packet came from, dead ends and, for the main flow, nodes already visited.
3. For each remaining neighbour it collects delay, loss, queue size and link weight.
4. ns-3 sends this to the Python controller over a TCP connection, as JSON.
5. The controller estimates each link's risk and chooses a next hop.
6. ns-3 forwards the packet. If there is no valid answer, it uses Dijkstra.
7. When the packet arrives, feedback is sent and the Q-table is updated.

The route is therefore built one hop at a time, not planned in full at the start.

### Q-learning

Q-learning is a form of reinforcement learning: it learns by trying actions and seeing the result.

| Term | Meaning here |
|---|---|
| State | Current node, destination and the condition of each neighbouring link |
| Action | The neighbour that receives the packet next |
| Reward | Minus the link weight for each hop, plus 20 on delivery, an extra minus 20 at a dead end |
| Q-value | Learned estimate of how good an action is in a state |

After feedback, the value is updated as follows:

```
Q(s,a) = Q(s,a) + α [ r + γ max Q(s',a') - Q(s,a) ]
```

The learning rate α is 0.1 and the discount factor γ is 0.9 in the live controller. It tries a random action 5% of the time, so that it can discover other routes. Measurements are grouped into categories to keep the number of states manageable.

### Random Forest

A Random Forest combines the answers of many decision trees. The live model, V3, has 500 trees with a maximum depth of 6. It predicts whether a link will fail within 2 seconds from five features:

| Feature | Meaning |
|---|---|
| `delay` | Current delay |
| `delay_mean3` | Average of up to three recent readings |
| `delay_diff` | Change since the previous reading |
| `delay_diff2` | Change in that change |
| `has_delay` | Whether a delay was measured |

The output is a risk score from 0 to 1.

### How the two work together

Q-learning leads the decision. Actions whose Q-values are within 0.16 of the best are treated as close choices, and the one with the lowest risk is picked, provided all of them have a risk score. For example, if two neighbours have Q-values of 10.0 and 9.9 with risks of 0.8 and 0.2, the second is chosen.

### What is measured

| Metric | Meaning |
|---|---|
| Packet delivery ratio | Share of sent packets that were received |
| Delay | Average time a packet takes to arrive |
| Throughput | Data received per second |
| Route success and cost | In offline tests, whether a route was found and how expensive it was |

### What we found

In the report's five-seed comparison:

| Metric | AI system | Dijkstra |
|---|---|---|
| Packet delivery ratio | 99.25% | 94.25% |
| Delay | 18.77 ms | 16.50 ms |
| Reported throughput | 0.087 Mbps | 0.147 Mbps |

The AI system delivered more packets, with higher delay and lower reported throughput. The report notes that its throughput measurement is not fully verified. Turning the Random Forest on did not show a consistent benefit, and rerouting before a failure was not demonstrated. Section 7 explains how far the results could be reproduced.

### Scope and future work

This is a research prototype in simulation, not a production router. Results apply to this topology, traffic and set of failures. Useful next steps are showing that a predicted failure changes the route in time, testing more seeds and topologies, and comparing against other routing protocols such as OSPF.

## 1. Required software

| Software | Version | Notes |
|---|---|---|
| Linux | Ubuntu 24.04 used to check this manual | |
| ns-3 | 3.47 | Network simulator |
| C++ compiler | g++ 13.3 checked | |
| CMake and Ninja | recent | Build tools |
| nlohmann/json | 3.11.3 checked | C++ JSON header. On Ubuntu: `nlohmann-json3-dev` |
| Python | 3.14.4 in the report; 3.12.3 checked here | |
| scikit-learn | 1.7.2 | Keep this version so the saved models load consistently |
| pandas, numpy, scipy, joblib, matplotlib | recent | |
| Git | any | |

## 2. Installation and setup

```bash
sudo apt update
sudo apt install git g++ cmake ninja-build nlohmann-json3-dev python3-venv

# Project
cd ~
git clone https://github.com/HeebaAamir/ResilientAI-Net.git
cd ResilientAI-Net
python3 -m venv .venv
source .venv/bin/activate
pip install scikit-learn==1.7.2 pandas numpy scipy joblib matplotlib

# ns-3.47
cd ~
git clone --depth 1 -b ns-3.47 https://github.com/nsnam/ns-3-dev-git.git ns-3.47
cp -r ~/ResilientAI-Net/ns3 ~/ns-3.47/scratch/resilientai-net

cd ~/ns-3.47
./ns3 configure --build-profile=default \
  --enable-modules=core,network,internet,point-to-point,applications,flow-monitor
cmake --build cmake-cache --target scratch_resilientai-net_resilientai-net
```

The program is created at
`~/ns-3.47/build/scratch/resilientai-net/ns3.47-resilientai-net-default`.

After editing C++ files, copy them into `scratch/resilientai-net` again and rebuild.

## 3. Datasets and inputs

| File | Used by | Contents |
|---|---|---|
| `data/resilientai_15node_dataset.csv` | `train_rf_v2.py`, `train_real_data.py` | 15-node per-link data, 12,930 rows, runs 0 to 37 |
| `data/final_per_link_metrics.csv` | `train_rf_link.py`, `make_plots.py` | Earlier 6-node, 7-link data |
| `data/final_multi_failure_dataset.csv` | `train_rf.py` | Earlier flow-level data |
| `data/resilientai_15node_queue_dataset.csv` | `train_rf_v3.py` | **Not in the repository** (see Known issues) |
| `q_learning/q_table_real_data_fine_delay.json` | Live controller | Pretrained Q-table (3,120 states) |
| `models/rf_15node_v3.joblib` | Live controller | Trained RF v3 model |

The two pretrained files are included, so **running the simulation needs no training**.

15-node data columns: `run_id, time, link_id, node_a, node_b, weight, delay_ms, loss_rate, queue_occ, link_up, future_failure`. A `delay_ms` of -1 means not measured.

## 4. How to run

Run everything from the repository root, because the program writes to the relative folder `data/`.

```bash
cd ~/ResilientAI-Net
SIM=~/ns-3.47/build/scratch/resilientai-net/ns3.47-resilientai-net-default
```

### Dijkstra baseline (no Python server)

```bash
$SIM --routingMode=dijkstra --mainPackets=80 --probePackets=0
```

### AI routing (two terminals)

Terminal 1:

```bash
cd ~/ResilientAI-Net && source .venv/bin/activate
rm -f q_learning/q_table_live_metrics.json   # start from the pretrained table
python3 -m q_learning.server
```

Wait for `Listening on 127.0.0.1:5000`. Then, in terminal 2:

```bash
$SIM --routingMode=ai --seed=42 --mainPackets=80 --probePackets=0
```

Stop the server with **Ctrl+C** so that it saves the Q-table. If the server is not running, AI mode falls back to Dijkstra, so check the log before trusting a result.

> The controller loads `q_table_live_metrics.json` whenever it exists and keeps learning into it. Delete it before every independent trial.

## 5. Commands and options

### Simulation options (`--name=value`)

| Option | Default | Meaning |
|---|---|---|
| `routingMode` | `ai` | `ai` or `dijkstra` |
| `seed`, `runNumber` | 1, 1 | Random number control |
| `sourceNode`, `destinationNode` | 0, 14 | Traffic endpoints |
| `mainPackets` | 10000 | Maximum main-flow packets |
| `probePackets` | 10000 | Probe packets per link; 0 disables probes |
| `trafficInterval` | 0.1 | Seconds between main packets |
| `failureTime`, `failureNodeA`, `failureNodeB` | 5, 6, 10 | First failure |
| `secondFailureTime`, `secondFailureNodeA`, `secondFailureNodeB` | 7, 6, 11 | Second failure |
| `degradationSteps`, `degradationInterval` | 3, 1.0 | Degradation schedule |
| `initialDelayMs`, `delayIncrementMs` | 5, 5 | Degraded delay |
| `maximumPacketErrorRate` | 0.10 | Peak packet error rate |
| `recoveryEnabled` | false | Restore failed links |
| `firstRestoreTime`, `secondRestoreTime` | 9, 10 | Restore times |

### Server environment variables

| Variable | Default | Meaning |
|---|---|---|
| `RESILIENTAI_USE_RF` | 1 | 0 disables the Random Forest |
| `RESILIENTAI_RANDOM_SEED` | unset | Seeds the controller's random choices |

Example: `RESILIENTAI_USE_RF=0 RESILIENTAI_RANDOM_SEED=42 python3 -m q_learning.server`

## 6. Expected output

In the simulation terminal:

```
LINK FAILURE: Node 6 - Node 10 at 5 seconds
[FLOW STATS] Flow=1 TX=50 RX=46 Lost=1 PDR=92% AvgDelay=20.1462 ms Throughput=0.0786213 Mbps
Simulation completed successfully!
```

In the server terminal:

```
[RF-OBSERVE] t=3.00 link risks={0: 0.48, 1: 0.0}
[RF-OVERRIDE] Q-learning=6 RF-assisted=7
Decision 1: node 0 -> 7
```

| Generated file | Contents |
|---|---|
| `data/resilientai_15node_queue_dataset_bidirectional.csv` | Per-link metrics each second |
| `multi_failure_dataset_v3.csv` | Flow metrics each second |
| `network_dataset.csv` | Final flow results |
| `first-network-flowmon.xml` | FlowMonitor output |
| `q_learning/q_table_live_metrics.json` | Updated Q-table |

CSV files are **appended to** on each run.

### Summarising a run

The main traffic can appear as several flows when the route changes, and replies and probes are listed too. This script adds up only the request flows (destination port 9):

```bash
cat > summarise.awk <<'AWK'
/^Flow [0-9]+:/ {req = /Destination port: 9$/}
/^\[FLOW STATS\]/ && req {
  for(i=1;i<=NF;i++){split($i,a,"=");v[a[1]]=a[2]}
  tx+=v["TX"]; rx+=v["RX"]; d+=v["RX"]*v["AvgDelay"]; t+=v["Throughput"]; req=0}
END {printf "TX=%d RX=%d PDR=%.2f%% Delay=%.4f ms Throughput=%.6f Mbps\n",tx,rx,100*rx/tx,d/rx,t}
AWK
$SIM --routingMode=dijkstra --mainPackets=80 --probePackets=0 > run.log
awk -f summarise.awk run.log
```

Throughput here is a **sum of per-flow rates**. It can exceed the real traffic rate when flows cover different time periods.

## 7. Reproducing the experiments

### 7.1 Dijkstra restoration and load experiments (report Table 11)

Add `--routingMode=dijkstra --seed=42 --probePackets=0` to each row. The options were worked out from the reported packet counts, then run.

| Experiment | Options | TX / RX obtained | Delay obtained / reported (ms) |
|---|---|---|---|
| Standard restoration | `--mainPackets=60 --recoveryEnabled=true` | 60 / 56 | 18.52 / 18.33 |
| Load sprint | `--mainPackets=80 --recoveryEnabled=true` | 80 / 76 | 16.56 / 16.42 |
| Early restoration | `--mainPackets=70 --recoveryEnabled=true --firstRestoreTime=8 --secondRestoreTime=9` | 70 / 66 | 17.39 / 17.23 |
| No recovery | `--mainPackets=50` | 50 / 46 | 20.15 / 19.91 |

Packet counts match the report. Delay is close but not identical, and summed throughput does not match Table 11.

With the load sprint options and seeds 42 to 46, RX was 76, 76, 76, 75, 73 (mean PDR 94.0%; Table 15 reports 94.25%).

### 7.2 RF on/off ablation (report Table 16)

Requires ns-3 at `~/ns-3.47` and no other server on port 5000.

```bash
cd ~/ResilientAI-Net && source .venv/bin/activate
python3 scripts/run_rf_ablation_batch.py   # seeds 44, 45, 46, RF on and off
python3 scripts/analyze_rf_ablation.py     # tables and plots in outputs/rf_ablation_batch/
```

The analysis script contains fixed values for seeds 42 and 43, and it overwrites the committed result files.

| Mean over seeds 42 to 46 | Report, RF off / on | Rerun at latest commit, RF off / on |
|---|---|---|
| PDR (%) | 98.75 / 97.75 | 99.25 / 99.25 |
| Delay (ms) | 17.63 / 17.52 | 15.65 / 15.37 |
| Throughput (Mbps) | 0.0866 / 0.0851 | 0.0880 / 0.0978 |

**The reported ablation was not reproduced by the latest code** (`5f25c71`). The report records commit `e5c2ded`, and the later commit changed the project. Try `git checkout e5c2ded`, then copy `ns3/` again and rebuild; this has not been tested. Neither set of results shows a consistent benefit from RF.

### 7.3 AI versus Dijkstra (report Table 15)

The original five-seed runner is not in the repository. To run a comparable trial, start the server as in section 4 with `RESILIENTAI_RANDOM_SEED=<seed>`, delete the live Q-table, then run:

```bash
$SIM --routingMode=ai --seed=<seed> --mainPackets=80 --probePackets=0 --recoveryEnabled=true > ai.log
awk -f summarise.awk ai.log
```

Repeat for seeds 42 to 46. These AI recovery trials were not rerun for this manual.

### 7.4 Offline training and model scripts

These scripts overwrite files in `models/` and `outputs/`, so use a copy of the repository.

```bash
python3 train_rf_v2.py          # feature sets, horizon, threshold, lead time (Table 14)
python3 q_learning/train.py     # synthetic training, 8,000 episodes
cp data/resilientai_15node_dataset.csv .
python3 q_learning/train_real_data.py
python3 inspect_link_data.py && python3 train_rf_link.py && python3 make_plots.py
python3 train_rf.py
```

| Script | Result obtained while checking |
|---|---|
| `train.py` | Route success 80.6% (Dijkstra 99.4%) |
| `train_real_data.py` | Route success 99.7%, mean cost 5.11 (Dijkstra 4.22) |

These are offline route tests, not packet delivery ratios.

## 8. Known issues and limits of reproduction

- `train_rf_v3.py` stops with `FileNotFoundError`: its queue dataset is not committed. The saved model can be used, but not retrained exactly.
- No script in the repository creates `q_table_real_data_fine_delay.json`.
- Scripts for Tables 9, 10, 13 and the Table 15 runner are not in the repository.
- `train_real_data.py` expects the dataset in the repository root, hence the `cp` above.
- The repository's previous README describes only the earlier 7-link RF stage.
- Successful rerouting *before* a failure has not been demonstrated.

## 9. Troubleshooting

| Problem | Fix |
|---|---|
| `nlohmann/json.hpp` not found | Install `nlohmann-json3-dev` |
| `Port 5000 is already in use` | Stop the old server |
| `Could not open data/...csv` | Run from the repository root |
| `No module named q_learning` | Run `python3 -m q_learning.server` from the root |
| Results change between runs | Delete the live Q-table and set both seeds |

## 10. Project layout

```
ns3/first-network.cc      main simulation
ns3/network/              topology and shared types
ns3/failures/             degradation, failure, restoration
ns3/metrics/              measurements and datasets
ns3/routing/              AI routing protocol, Dijkstra, packet tag
ns3/controller/           C++ to Python connection
q_learning/               server, controller, agent, state, RF predictor
scripts/                  RF ablation runner and analysis
train_rf_v3.py            trains the live RF model
data/  models/  outputs/  inputs, saved models, results
```

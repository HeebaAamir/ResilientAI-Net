import csv
import random
import heapq
from pathlib import Path
from collections import defaultdict

try:
    from .agent import QLearningAgent
    from .environment import LINKS, build_state, get_available_actions
    from .q_table_storage import save_q_table
except ImportError:
    from agent import QLearningAgent
    from environment import LINKS, build_state, get_available_actions
    from q_table_storage import save_q_table

ROOT = Path(__file__).resolve().parents[1]
DATASET = ROOT / "resilientai_15node_dataset.csv"
Q_OUTPUT = ROOT / "q_learning" / "q_table_real_data.json"
RESULT_OUTPUT = ROOT / "q_learning" / "real_data_evaluation.csv"

TRAIN_RUNS = {0, 1}
TEST_RUNS = {2}
EPOCHS = 100
MAX_STEPS = 20
SEED = 42

PAIRS = [(s, d) for s in range(6) for d in range(10, 15)]


def load_snapshots():
    grouped = defaultdict(list)

    with DATASET.open(newline="") as f:
        for row in csv.DictReader(f):
            grouped[(int(row["run_id"]), float(row["time"]))].append(row)

    snapshots = []

    for (run_id, timestamp), rows in sorted(grouped.items()):
        links = {}

        for row in rows:
            lid = int(row["link_id"])

            if lid not in LINKS or lid in links:
                raise ValueError(f"Unexpected or duplicate link ID: {lid}")

            a, b, weight = LINKS[lid]

            if {int(row["node_a"]), int(row["node_b"])} != {a, b}:
                raise ValueError(f"Endpoint mismatch on link {lid}")

            if float(row["weight"]) != float(weight):
                raise ValueError(f"Weight mismatch on link {lid}")

            up = int(row["link_up"]) == 1
            delay = float(row["delay_ms"])
            loss = float(row["loss_rate"])
            queue = float(row["queue_occ"])

            links[lid] = {
                "up": up,
                "delay": delay if up and delay >= 0 else None,
                "loss": loss if up and loss >= 0 else None,
                "queue": queue if up and queue >= 0 else None,
            }

        if set(links) != set(LINKS):
            raise ValueError(
                f"Snapshot {run_id}/{timestamp} does not contain all 30 links"
            )

        graph = {n: [] for edge in LINKS.values() for n in edge[:2]}

        for lid, metric in links.items():
            if not metric["up"]:
                continue

            a, b, weight = LINKS[lid]

            for current, neighbor in ((a, b), (b, a)):
                graph[current].append({
                    "node_id": neighbor,
                    "link_id": lid,
                    "weight": weight,
                    "delay_ms": metric["delay"] if metric["delay"] is not None else -1,
                    "loss_rate": metric["loss"] if metric["loss"] is not None else -1,
                    "queue_occupancy": metric["queue"] if metric["queue"] is not None else -1,
                    "risk": None,
                })

        snapshots.append({
            "run_id": run_id,
            "time": timestamp,
            "links": links,
            "graph": graph,
        })

    return snapshots


def link_cost(lid, links):
    # Real measured delay is used when available; unknown delay adds no penalty.
    weight = LINKS[lid][2]
    delay = links[lid]["delay"]
    return weight + (delay / 5.0 if delay is not None else 0.0)


def dijkstra(snapshot, source, destination):
    distances = {source: 0.0}
    previous = {}
    queue = [(0.0, source)]

    while queue:
        cost, node = heapq.heappop(queue)

        if cost != distances.get(node):
            continue

        if node == destination:
            break

        for edge in snapshot["graph"][node]:
            nxt = edge["node_id"]
            new_cost = cost + link_cost(edge["link_id"], snapshot["links"])

            if new_cost < distances.get(nxt, float("inf")):
                distances[nxt] = new_cost
                previous[nxt] = node
                heapq.heappush(queue, (new_cost, nxt))

    if destination not in distances:
        return None, float("inf")

    path = [destination]
    while path[-1] != source:
        path.append(previous[path[-1]])

    return list(reversed(path)), distances[destination]


def state_and_actions(snapshot, node, destination, visited):
    candidates = [
        edge for edge in snapshot["graph"][node]
        if edge["node_id"] not in visited
    ]

    state = build_state(node, destination, candidates, include_metrics=True)
    actions = get_available_actions(candidates)
    return state, actions


def episode(agent, snapshot, source, destination, epsilon, training):
    node = source
    visited = {source}
    path = [source]
    total_cost = 0.0

    for _ in range(MAX_STEPS):
        state, actions = state_and_actions(
            snapshot, node, destination, visited
        )

        if not actions:
            return False, total_cost, path

        action = agent.choose_action(state, actions, epsilon)

        edge = next(
            e for e in snapshot["graph"][node]
            if e["node_id"] == action
        )

        lid = edge["link_id"]
        cost = link_cost(lid, snapshot["links"])
        total_cost += cost

        next_visited = visited | {action}
        reached = action == destination

        if reached:
            next_state, next_actions = None, []
            reward = -cost
        else:
            next_state, next_actions = state_and_actions(
                snapshot, action, destination, next_visited
            )
            trapped = not next_actions
            reward = -cost - (10.0 if trapped else 0.0)

        if training:
            agent.update(
                state, action, reward,
                next_state, next_actions,
                done=reached or not next_actions
            )

        path.append(action)

        if reached:
            return True, total_cost, path

        if not next_actions:
            return False, total_cost, path

        node = action
        visited = next_visited

    return False, total_cost, path


def main():
    random.seed(SEED)
    snapshots = load_snapshots()

    train = [s for s in snapshots if s["run_id"] in TRAIN_RUNS]
    test = [s for s in snapshots if s["run_id"] in TEST_RUNS]

    if not train or not test:
        raise ValueError("Expected training runs 0,1 and test run 2")

    agent = QLearningAgent(learning_rate=0.1, discount_factor=1.0)

    cases = []
    for snapshot in train:
        for source, destination in PAIRS:
            path, _ = dijkstra(snapshot, source, destination)
            if path is not None:
                cases.append((snapshot, source, destination))

    if not cases:
        raise RuntimeError("No connected training cases found")

    total = EPOCHS * len(cases)
    count = 0

    print(f"Loaded {len(snapshots)} real snapshots")
    print(f"Training snapshots: {len(train)}")
    print(f"Test snapshots: {len(test)}")
    print(f"Training episodes: {total}")

    for epoch in range(EPOCHS):
        random.shuffle(cases)

        for snapshot, source, destination in cases:
            progress = count / max(total - 1, 1)
            epsilon = max(0.05, 1.0 - 0.95 * progress)

            episode(
                agent, snapshot, source, destination,
                epsilon, training=True
            )
            count += 1

        if (epoch + 1) % 10 == 0:
            print(
                f"Epoch {epoch + 1}/{EPOCHS} | "
                f"Q-table states: {len(agent.q_table)}"
            )

    save_q_table(agent, Q_OUTPUT)
    print(f"Saved Q-table: {Q_OUTPUT}")

    results = []

    for snapshot in test:
        for source, destination in PAIRS:
            baseline_path, baseline_cost = dijkstra(
                snapshot, source, destination
            )

            if baseline_path is None:
                continue

            success, learned_cost, learned_path = episode(
                agent, snapshot, source, destination,
                epsilon=0.0, training=False
            )

            results.append({
                "run_id": snapshot["run_id"],
                "time": snapshot["time"],
                "source": source,
                "destination": destination,
                "q_success": int(success),
                "q_cost": round(learned_cost, 4) if success else "",
                "q_hops": len(learned_path) - 1,
                "q_path": "-".join(map(str, learned_path)),
                "dijkstra_cost": round(baseline_cost, 4),
                "dijkstra_hops": len(baseline_path) - 1,
                "dijkstra_path": "-".join(map(str, baseline_path)),
            })

    with RESULT_OUTPUT.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(results[0]))
        writer.writeheader()
        writer.writerows(results)

    successful = [r for r in results if r["q_success"]]
    avg_q = (
        sum(r["q_cost"] for r in successful) / len(successful)
        if successful else float("nan")
    )
    avg_d = (
        sum(r["dijkstra_cost"] for r in results) / len(results)
        if results else float("nan")
    )

    print("\n===== REAL-DATA REPLAY EVALUATION =====")
    print(f"Evaluated cases: {len(results)}")
    print(f"Q-learning successes: {len(successful)}")
    print(f"Q-learning success rate: {100 * len(successful) / len(results):.1f}%")
    print(f"Average Q-learning cost (successful routes): {avg_q:.3f}")
    print(f"Average Dijkstra cost: {avg_d:.3f}")
    print(f"Q-table states: {len(agent.q_table)}")
    print(f"Results saved: {RESULT_OUTPUT}")
    print("Route success is inferred from graph connectivity, not packet delivery.")
    print("Run 2 repeats the training failure pattern; this is not unseen-failure validation.")


if __name__ == "__main__":
    main()

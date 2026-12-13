
import random
import heapq

try:
    from .agent import QLearningAgent
    from .environment import LINKS, build_state, get_available_actions
    from .q_table_storage import save_q_table
except ImportError:
    from agent import QLearningAgent
    from environment import LINKS, build_state, get_available_actions
    from q_table_storage import save_q_table


# --------------------------------------------------
# Training configuration
# --------------------------------------------------

# Number of simulated routing episodes.
EPISODES = 8000

# Maximum number of hops allowed in one episode.
MAX_STEPS = 20

# Probability that an individual link fails.
FAILURE_PROBABILITY = 0.08

# Q-learning parameters.
LEARNING_RATE = 0.1
DISCOUNT_FACTOR = 0.9

# Epsilon controls exploration and exploitation.
START_EPSILON = 1.0
MIN_EPSILON = 0.05

# Rewards for successful delivery and failed routing.
SUCCESS_REWARD = 20.0
FAILURE_REWARD = -20.0

# Penalty is calculated using the direct link weight.
RANDOM_SEED = 42


# --------------------------------------------------
# Network construction
# --------------------------------------------------

# Extract all node IDs from the actual ns-3 topology.
NODES = set()

for node_a, node_b, weight in LINKS.values():
    NODES.add(node_a)
    NODES.add(node_b)


def build_graph(active_links):
    """
    Construct an undirected graph containing only active links.

    Each edge stores its neighboring node and direct link weight.
    No shortest-path information is stored in this graph.
    """

    graph = {node: [] for node in NODES}

    for link_id in active_links:
        node_a, node_b, weight = LINKS[link_id]

        graph[node_a].append((node_b, weight))
        graph[node_b].append((node_a, weight))

    return graph


def generate_episode_graph(rng=random):
    """
    Generate one network scenario by randomly disabling links.

    Unlike the previous version, this function does not use
    Dijkstra to check connectivity or regenerate the graph.

    Disconnected scenarios are kept because Q-learning must
    learn to handle network failures itself.
    """

    all_link_ids = list(LINKS.keys())

    active_links = {
        link_id
        for link_id in all_link_ids
        if rng.random() > FAILURE_PROBABILITY
    }

    graph = build_graph(active_links)

    # Generate one consistent metric observation per active link.
    # These values remain fixed for the entire episode.
    link_metrics = {}

    for link_id in active_links:
        link_metrics[link_id] = {
            "delay_ms": rng.uniform(1.0, 20.0),
            "loss_rate": rng.choice(
                [0.0, 0.01, 0.03, 0.07, 0.12]
            ),
            "queue_occupancy": rng.randint(0, 25),
            "risk": None
        }

    return graph, link_metrics


def get_link_info(current_node, neighbor_node):
    """
    Return the ID and original direct weight of a physical link.

    This information comes directly from the network topology,
    not from Dijkstra or any estimated remaining route.
    """

    for link_id, (node_a, node_b, weight) in LINKS.items():

        if (
            (node_a == current_node and node_b == neighbor_node)
            or
            (node_b == current_node and node_a == neighbor_node)
        ):
            return link_id, weight

    raise ValueError(
        f"No link found between {current_node} and {neighbor_node}"
    )


def can_reach_destination(graph, start, destination):
    """Check reachability using active episode links."""

    visited = {start}
    stack = [start]

    while stack:
        current = stack.pop()

        if current == destination:
            return True

        for neighbor, _ in graph[current]:
            if neighbor not in visited:
                visited.add(neighbor)
                stack.append(neighbor)

    return False


def get_neighbors(
    graph,
    current_node,
    destination,
    previous_node=None,
    link_metrics=None
):
    """Return neighbors compatible with live ns-3 filtering."""

    neighbors = []

    for neighbor_id, link_weight in graph[current_node]:
        if neighbor_id == previous_node:
            continue

        if not can_reach_destination(graph, neighbor_id, destination):
            continue

        link_id, _ = get_link_info(current_node, neighbor_id)

        metrics = (
            link_metrics.get(link_id, {})
            if link_metrics is not None
            else {}
        )

        neighbors.append({
            "node_id": neighbor_id,
            "delay_ms": metrics.get("delay_ms", -1),
            "loss_rate": metrics.get("loss_rate", -1),
            "queue_occupancy": metrics.get("queue_occupancy", -1),
            "risk": metrics.get("risk")
        })

    return neighbors


def calculate_metric_penalty(neighbor):
    """Calculate an experimental penalty from observed link metrics."""

    delay = neighbor["delay_ms"]
    loss = neighbor["loss_rate"]
    queue = neighbor["queue_occupancy"]

    return (
        0.05 * delay
        + 20.0 * loss
        + 0.1 * queue
    )


# --------------------------------------------------
# Q-learning training
# --------------------------------------------------

def run_training_episode(agent, source, destination, epsilon):
    """
    Run one independent Q-learning routing episode.

    The agent learns using:
    - Direct link weights from the topology.
    - Available neighboring nodes.
    - Rewards for successful delivery.
    - Penalties for expensive links and failed routes.

    Dijkstra is not used anywhere in this function.
    """

    # Generate a random network with potentially failed links.
    graph, link_metrics = generate_episode_graph()

    current_node = source
    previous_node = None
    total_reward = 0.0

    for step in range(MAX_STEPS):

        # Stop if the destination has been reached.
        if current_node == destination:
            return total_reward, True

        # Get all physically available, unvisited neighbors.
        neighbors = get_neighbors(
            graph,
            current_node,
            destination,
            previous_node,
            link_metrics
        )

        # No available neighbor means the route has failed.
        if not neighbors:
            return total_reward + FAILURE_REWARD, False

        # Construct the state using local network information.
        state = build_state(
            current_node,
            destination,
            neighbors
        )

        valid_actions = get_available_actions(neighbors)

        # Select the next hop using epsilon-greedy exploration.
        action = agent.choose_action(
            state,
            valid_actions,
            epsilon
        )

        if action is None:
            return total_reward + FAILURE_REWARD, False

        # Obtain only the direct cost of the selected link.
        _, link_weight = get_link_info(
            current_node,
            action
        )

        # Penalize both direct topology cost and link conditions.
        selected_neighbor = next(
            item for item in neighbors
            if item["node_id"] == action
        )

        metric_penalty = calculate_metric_penalty(
            selected_neighbor
        )

        reward = -float(link_weight) - metric_penalty

        # Add the forwarding reward to the episode total.
        total_reward += reward

        # Successful delivery gives a positive terminal reward.
        if action == destination:

            final_reward = reward + SUCCESS_REWARD
            total_reward += SUCCESS_REWARD

            agent.update(
                state,
                action,
                final_reward,
                None,
                [],
                done=True
            )

            return total_reward, True

        # Record the visited node to prevent routing loops.
        # Observe neighbors from the selected next node.
        next_neighbors = get_neighbors(
            graph,
            action,
            destination,
            current_node,
            link_metrics
        )

        # If no further move is possible, penalize the decision.
        if not next_neighbors:

            agent.update(
                state,
                action,
                reward + FAILURE_REWARD,
                None,
                [],
                done=True
            )

            return total_reward + FAILURE_REWARD, False

        next_state = build_state(
            action,
            destination,
            next_neighbors
        )

        next_actions = get_available_actions(next_neighbors)

        # Reaching the hop limit is also a failed episode.
        if step == MAX_STEPS - 1:

            agent.update(
                state,
                action,
                reward + FAILURE_REWARD,
                None,
                [],
                done=True
            )

            return total_reward + FAILURE_REWARD, False

        # Update the Q-value using the next observed state.
        agent.update(
            state,
            action,
            reward,
            next_state,
            next_actions,
            done=False
        )

        previous_node = current_node
        current_node = action

    return total_reward + FAILURE_REWARD, False


# --------------------------------------------------
# Dijkstra baseline
# --------------------------------------------------

def shortest_path(graph, source, destination):
    """
    Find the shortest route using Dijkstra's algorithm.

    IMPORTANT:
    This function is used ONLY for baseline evaluation.
    Its output is never passed into Q-learning states,
    action selection, training or rewards.
    """

    distances = {
        node: float("inf")
        for node in graph
    }

    distances[source] = 0
    queue = [(0, source)]

    while queue:

        current_cost, current_node = heapq.heappop(queue)

        if current_cost != distances[current_node]:
            continue

        if current_node == destination:
            break

        for neighbor, weight in graph[current_node]:

            new_cost = current_cost + weight

            if new_cost < distances[neighbor]:

                distances[neighbor] = new_cost

                heapq.heappush(
                    queue,
                    (new_cost, neighbor)
                )

    return distances[destination]


# --------------------------------------------------
# Q-learning evaluation
# --------------------------------------------------

def evaluate_agent(agent, test_episodes=500):
    """
    Evaluate Q-learning and Dijkstra on identical test scenarios.

    Both algorithms receive the same topology and link failures.

    Disconnected scenarios count as failures for BOTH algorithms.
    """

    q_successes = 0
    q_total_cost = 0.0

    dijkstra_successes = 0
    dijkstra_total_cost = 0.0

    # Use a separate random generator for reproducible test scenarios.
    # This prevents evaluation scenarios from depending on the
    # random numbers consumed during training.
    test_rng = random.Random(RANDOM_SEED + 1)

    for _ in range(test_episodes):

        # Select the same type of source and destination pairs.
        source = test_rng.choice(list(range(0, 6)))
        destination = test_rng.choice(list(range(10, 15)))

        # Both algorithms are tested on exactly this graph.
        graph, link_metrics = generate_episode_graph(test_rng)

        # Calculate Dijkstra's result only for baseline comparison.
        optimal_cost = shortest_path(
            graph,
            source,
            destination
        )

        # Evaluate Q-learning independently.
        current_node = source
        previous_node = None
        route_cost = 0.0
        reached = False

        for _ in range(MAX_STEPS):

            if current_node == destination:
                reached = True
                break

            neighbors = get_neighbors(
                graph,
                current_node,
                destination,
                previous_node,
                link_metrics
            )

            if not neighbors:
                break

            state = build_state(
                current_node,
                destination,
                neighbors
            )

            actions = get_available_actions(neighbors)

            # Epsilon = 0 disables random exploration.
            action = agent.choose_action(
                state,
                actions,
                epsilon=0.0
            )

            if action is None:
                break

            # Add only the direct cost of the selected link.
            _, weight = get_link_info(
                current_node,
                action
            )

            route_cost += weight

            if action == destination:
                reached = True
                break

            previous_node = current_node
            current_node = action

        # Count successful Q-learning deliveries.
        if reached:
            q_successes += 1
            q_total_cost += route_cost

        # Count Dijkstra success on the same scenario.
        if optimal_cost != float("inf"):
            dijkstra_successes += 1
            dijkstra_total_cost += optimal_cost

    # Display results using the same total number of test episodes.
    print("\nEvaluation results")
    print("------------------")

    print(
        f"Q-learning success rate: "
        f"{q_successes}/{test_episodes} "
        f"({q_successes / test_episodes * 100:.2f}%)"
    )

    print(
        f"Dijkstra success rate: "
        f"{dijkstra_successes}/{test_episodes} "
        f"({dijkstra_successes / test_episodes * 100:.2f}%)"
    )

    if q_successes:
        print(
            f"Q-learning average route cost: "
            f"{q_total_cost / q_successes:.2f}"
        )

    if dijkstra_successes:
        print(
            f"Dijkstra average route cost: "
            f"{dijkstra_total_cost / dijkstra_successes:.2f}"
        )


# --------------------------------------------------
# Main training program
# --------------------------------------------------

def main():
    """Train Q-learning, save its Q-table and evaluate its policy."""

    random.seed(RANDOM_SEED)

    agent = QLearningAgent(
        learning_rate=LEARNING_RATE,
        discount_factor=DISCOUNT_FACTOR
    )

    print("Starting independent Q-learning training...")
    print(f"Training episodes: {EPISODES}")
    print(f"Network nodes: {len(NODES)}")
    print(f"Network links: {len(LINKS)}")

    successful_episodes = 0

    for episode in range(EPISODES):

        # Randomly choose an access node and a core destination.
        source = random.choice(list(range(0, 6)))
        destination = random.choice(list(range(10, 15)))

        # Gradually reduce exploration as training progresses.
        progress = episode / EPISODES

        epsilon = max(
            MIN_EPSILON,
            START_EPSILON * (1 - progress)
        )

        _, success = run_training_episode(
            agent,
            source,
            destination,
            epsilon
        )

        if success:
            successful_episodes += 1

        # Print progress after every 1000 episodes.
        if (episode + 1) % 1000 == 0:

            print(
                f"Episode {episode + 1}/{EPISODES} | "
                f"Successes: {successful_episodes} | "
                f"Epsilon: {epsilon:.3f} | "
                f"States: {len(agent.q_table)}"
            )

    # Save the newly learned Q-table.
    save_q_table(agent)

    print("\nTraining completed.")
    print(f"Successful episodes: {successful_episodes}")
    print(f"Learned states: {len(agent.q_table)}")
    print("Q-table saved.")

    # Compare the trained policy against the separate baseline.
    evaluate_agent(agent)


if __name__ == "__main__":
    main()

import random


class QLearningAgent:

    def __init__(self, learning_rate=0.1, discount_factor=0.9):
        self.learning_rate = learning_rate
        self.discount_factor = discount_factor

        # Q-values are stored for each state-action pair.
        self.q_table = {}

        # Count metric-aware states initialized from topology-only states.
        self.metric_fallback_initializations = 0

    @staticmethod
    def _get_topology_only_state(state):
        """
        Create an equivalent state with all link metrics set to U.

        State format:
        (current_node, destination, (neighbor tuples...))

        Neighbor format:
        (neighbor_id, link_id, weight, delay, loss, queue, risk)
        """

        current_node, destination, neighbors = state

        topology_neighbors = []

        for neighbor in neighbors:
            if len(neighbor) != 7:
                return None

            topology_neighbors.append(
                (
                    neighbor[0],
                    neighbor[1],
                    neighbor[2],
                    "U",
                    "U",
                    "U",
                    "U"
                )
            )

        return (
            current_node,
            destination,
            tuple(sorted(topology_neighbors))
        )

    def _ensure_state(self, state):
        """
        Initialize an unseen state using its topology-only equivalent,
        if that equivalent already exists in the Q-table.
        """

        if state in self.q_table:
            return

        fallback_state = self._get_topology_only_state(state)

        if (
            fallback_state is not None
            and fallback_state != state
            and fallback_state in self.q_table
        ):
            # Copy the action values, not the original dictionary.
            self.q_table[state] = dict(
                self.q_table[fallback_state]
            )

            self.metric_fallback_initializations += 1

        else:
            self.q_table[state] = {}

    def get_q_value(self, state, action):

        self._ensure_state(state)

        if action not in self.q_table[state]:
            self.q_table[state][action] = 0.0

        return self.q_table[state][action]

    def choose_action(self, state, valid_actions, epsilon):

        if not valid_actions:
            return None

        # Ensure unseen metric-aware states inherit existing knowledge.
        self._ensure_state(state)

        # Exploration: choose a random available action.
        if random.random() < epsilon:
            return random.choice(valid_actions)

        # Exploitation: choose the neighbor with the highest Q-value.
        q_values = {
            action: self.get_q_value(state, action)
            for action in valid_actions
        }

        best_value = max(q_values.values())

        # Randomly break ties between equally good actions.
        best_actions = [
            action for action, value in q_values.items()
            if value == best_value
        ]

        return random.choice(best_actions)

    def update(self, state, action, reward, next_state,
               next_valid_actions, done=False):

        current_value = self.get_q_value(state, action)

        # No future reward if the destination has been reached.
        if done or not next_valid_actions:
            target = reward
        else:
            max_next_value = max(
                self.get_q_value(next_state, next_action)
                for next_action in next_valid_actions
            )

            target = reward + (
                self.discount_factor * max_next_value
            )

        # Q-learning update rule.
        new_value = current_value + self.learning_rate * (
            target - current_value
        )

        self.q_table[state][action] = new_value

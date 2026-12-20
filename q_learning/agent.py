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

    def choose_action(
        self,
        state,
        valid_actions,
        epsilon,
        risk_by_action=None,
        rf_q_gap=0.0
    ):

        if not valid_actions:
            return None

        self._ensure_state(state)

        # Initialize Q-values for every currently valid action.
        # Do this before exploration so an epsilon-greedy decision
        # cannot leave a newly created state with an empty action map.
        q_values = {
            action: self.get_q_value(state, action)
            for action in valid_actions
        }

        # Preserve epsilon-greedy exploration.
        if random.random() < epsilon:
            return random.choice(valid_actions)

        best_value = max(q_values.values())

        # Original Q-learning decision.
        best_actions = [
            action
            for action, value in q_values.items()
            if value == best_value
        ]

        q_learning_choice = random.choice(best_actions)

        # Find actions sufficiently close to the best Q-value.
        candidate_actions = [
            action
            for action, value in q_values.items()
            if best_value - value <= rf_q_gap
        ]

        # RF assists only when all candidates have predictions.
        if risk_by_action:
            available_risks = {
                action: risk_by_action[action]
                for action in candidate_actions
                if action in risk_by_action
            }

            if (
                available_risks
                and len(available_risks) == len(candidate_actions)
            ):
                lowest_risk = min(available_risks.values())

                safest_actions = [
                    action
                    for action, risk in available_risks.items()
                    if risk == lowest_risk
                ]

                selected_action = random.choice(safest_actions)

                if selected_action != q_learning_choice:
                    print(
                        f"[RF-OVERRIDE] Q-learning={q_learning_choice} "
                        f"RF-assisted={selected_action}"
                    )

                return selected_action

        # Fall back to the original Q-learning decision.
        return q_learning_choice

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

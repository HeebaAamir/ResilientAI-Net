
import random

class QLearningAgent:

    def __init__(self, learning_rate=0.1, discount_factor=0.9):
        self.learning_rate = learning_rate
        self.discount_factor = discount_factor

        # Q-values are stored for each state-action pair
        self.q_table = {}

    def get_q_value(self, state, action):

        if state not in self.q_table:
            self.q_table[state] = {}

        if action not in self.q_table[state]:
            self.q_table[state][action] = 0.0

        return self.q_table[state][action]

    def choose_action(self, state, valid_actions, epsilon):

        if not valid_actions:
            return None

        # Exploration: choose a random available neighbor
        if random.random() < epsilon:
            return random.choice(valid_actions)

        # Exploitation: choose the neighbor with the highest Q-value
        q_values = {
            action: self.get_q_value(state, action)
            for action in valid_actions
        }

        best_value = max(q_values.values())

        # Randomly break ties between equally good actions
        best_actions = [
            action for action, value in q_values.items()
            if value == best_value
        ]

        return random.choice(best_actions)

    def update(self, state, action, reward, next_state,
               next_valid_actions, done=False):

        current_value = self.get_q_value(state, action)

        # No future reward if the destination has been reached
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

        # Q-learning update rule
        new_value = current_value + self.learning_rate * (
            target - current_value
        )

        self.q_table[state][action] = new_value


import json
import os
from pathlib import Path


DEFAULT_PATH = Path(__file__).resolve().parent / "q_table.json"


def save_q_table(agent, file_path=DEFAULT_PATH):
    """Save the agent's Q-table as JSON."""

    file_path = Path(file_path)
    file_path.parent.mkdir(parents=True, exist_ok=True)

    data = []

    for state, actions in agent.q_table.items():
        state_data = [
            state[0],
            state[1],
            [list(neighbor) for neighbor in state[2]]
        ]

        action_data = [
            {
                "action": action,
                "value": value
            }
            for action, value in actions.items()
        ]

        data.append({
            "state": state_data,
            "actions": action_data
        })

    temporary_path = file_path.with_suffix(".tmp")

    with open(temporary_path, "w", encoding="utf-8") as file:
        json.dump(data, file, indent=4)

    os.replace(temporary_path, file_path)


def load_q_table(agent, file_path=DEFAULT_PATH):
    """Load a previously saved Q-table."""

    file_path = Path(file_path)

    if not file_path.exists():
        print("No saved Q-table found. Starting with an empty Q-table.")
        return

    with open(file_path, "r", encoding="utf-8") as file:
        data = json.load(file)

    loaded_table = {}

    for record in data:
        state_data = record["state"]

        state = (
            int(state_data[0]),
            int(state_data[1]),
            tuple(
                tuple(neighbor)
                for neighbor in state_data[2]
            )
        )

        actions = {}

        for item in record["actions"]:
            action = int(item["action"])
            value = float(item["value"])
            actions[action] = value

        loaded_table[state] = actions

    agent.q_table = loaded_table

    print(
        f"Loaded {len(agent.q_table)} states "
        "from the saved Q-table."
    )

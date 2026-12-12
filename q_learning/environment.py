
# Network topology and state construction for Q-learning

# Link ID: (node_a, node_b, original_link_weight)
LINKS = {
    0: (0, 6, 1),
    1: (0, 7, 2),
    2: (1, 6, 1),
    3: (1, 8, 2),
    4: (2, 7, 1),
    5: (2, 8, 2),
    6: (3, 8, 1),
    7: (3, 9, 2),
    8: (4, 7, 1),
    9: (4, 9, 2),
    10: (5, 8, 1),
    11: (5, 9, 2),
    12: (6, 10, 1),
    13: (6, 11, 2),
    14: (7, 11, 1),
    15: (7, 12, 2),
    16: (8, 12, 1),
    17: (8, 13, 2),
    18: (9, 13, 1),
    19: (9, 14, 2),
    20: (10, 11, 1),
    21: (10, 12, 2),
    22: (10, 13, 3),
    23: (11, 12, 1),
    24: (11, 14, 2),
    25: (12, 13, 1),
    26: (12, 14, 2),
    27: (13, 14, 1),
    28: (10, 14, 3),
    29: (11, 13, 3)
}


# Build a lookup from node pairs to link IDs.
LINK_LOOKUP = {}

for link_id, (node_a, node_b, weight) in LINKS.items():
    LINK_LOOKUP[(node_a, node_b)] = link_id
    LINK_LOOKUP[(node_b, node_a)] = link_id


def get_link_id(current_node, neighbor_node):
    """Return the link ID connecting two neighboring nodes."""

    return LINK_LOOKUP.get((current_node, neighbor_node))


def get_available_actions(neighbors):
    """Return the node IDs of currently available neighbors."""

    return sorted(
        neighbor["node_id"]
        for neighbor in neighbors
    )


def get_delay_category(delay):
    if delay is None or delay < 0:
        return "U"

    if delay <= 2:
        return "L"
    elif delay <= 5:
        return "M"
    else:
        return "H"


def get_loss_category(loss):
    if loss is None or loss < 0:
        return "U"

    if loss == 0:
        return "L"
    elif loss <= 0.05:
        return "M"
    else:
        return "H"


def get_queue_category(queue):
    if queue is None or queue < 0:
        return "U"

    if queue <= 5:
        return "L"
    elif queue <= 15:
        return "M"
    else:
        return "H"


def get_risk_category(risk):
    if risk is None:
        return "U"

    if risk <= 0.30:
        return "L"
    elif risk <= 0.70:
        return "M"
    else:
        return "H"


def build_state(current_node, destination, neighbors):
    """
    Build a hashable state using the current node,
    destination, and measurements of available neighbors.

    Each neighbor is expected to contain:
    node_id, delay_ms, loss_rate, queue_occupancy.

    Risk is optional until RF integration.
    """

    neighbor_states = []

    for neighbor in neighbors:
        neighbor_id = neighbor["node_id"]

        link_id = get_link_id(current_node, neighbor_id)

        if link_id is None:
            raise ValueError(
                f"No topology link found between "
                f"nodes {current_node} and {neighbor_id}."
            )

        delay = neighbor.get("delay_ms")
        loss = neighbor.get("loss_rate")
        queue = neighbor.get("queue_occupancy")
        risk = neighbor.get("risk")

        neighbor_states.append((
            neighbor_id,
            link_id,
            get_delay_category(delay),
            get_loss_category(loss),
            get_queue_category(queue),
            get_risk_category(risk)
        ))

    # Sorting ensures the same state representation
    # regardless of the order in which neighbors arrive.
    neighbor_states.sort()

    return (
        current_node,
        destination,
        tuple(neighbor_states)
    )

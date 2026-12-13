
# Network topology and state construction for Q-learning

# Link ID: (node_a, node_b, original_link_weight)
# Link IDs match the order in ns3/network/topology.cc.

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


# Create lookup for both directions because links are undirected.
LINK_LOOKUP = {}

for link_id, (node_a, node_b, weight) in LINKS.items():
    LINK_LOOKUP[(node_a, node_b)] = (link_id, weight)
    LINK_LOOKUP[(node_b, node_a)] = (link_id, weight)


def get_link_info(current_node, neighbor_node):
    """Return the link ID and original weight between two nodes."""

    link = LINK_LOOKUP.get((current_node, neighbor_node))

    if link is None:
        raise ValueError(
            f"No topology link between nodes "
            f"{current_node} and {neighbor_node}"
        )

    return link


def get_available_actions(neighbors):
    """Return valid next-hop node IDs."""

    return sorted({
        int(neighbor["node_id"])
        for neighbor in neighbors
    })


def get_delay_category(delay):
    """Use finer delay categories to reduce state aliasing."""

    if delay is None or delay < 0:
        return "U"
    elif delay <= 1:
        return "VL"
    elif delay <= 2:
        return "L"
    elif delay <= 2.5:
        return "M"
    elif delay <= 3:
        return "MH"
    elif delay <= 5:
        return "H"
    else:
        return "VH"


def get_loss_category(loss):
    """Categorize packet loss. Negative values mean unknown."""

    if loss is None or loss < 0:
        return "U"

    if loss == 0:
        return "L"
    elif loss <= 0.05:
        return "M"
    else:
        return "H"


def get_queue_category(queue):
    """Categorize queue occupancy."""

    if queue is None or queue < 0:
        return "U"

    if queue <= 5:
        return "L"
    elif queue <= 15:
        return "M"
    else:
        return "H"


def get_risk_category(risk):
    """Categorize RF-predicted link risk."""

    if risk is None or risk < 0:
        return "U"

    if risk <= 0.30:
        return "L"
    elif risk <= 0.70:
        return "M"
    else:
        return "H"



def build_state(current_node, destination, neighbors, include_metrics=True):
    """
    Build the Q-learning state using direct topology information
    and available network metrics.

    Dijkstra's path_cost is deliberately ignored.
    """

    neighbor_states = []

    for neighbor in neighbors:
        neighbor_id = int(neighbor["node_id"])

        # Get the direct link information from our topology.
        link_id, link_weight = get_link_info(
            current_node,
            neighbor_id
        )

        # Training currently uses unknown metric categories.
        # Keep live states compatible until metric-aware training
        # and RF risk integration are implemented.
        if include_metrics:
            delay = neighbor.get("delay_ms", -1)
            loss = neighbor.get("loss_rate", -1)
            queue = neighbor.get("queue_occupancy", -1)
            risk = neighbor.get("risk", None)
        else:
            delay = -1
            loss = -1
            queue = -1
            risk = None

        # Build the state using direct link information only.
        neighbor_state = (
            neighbor_id,
            link_id,
            link_weight,
            get_delay_category(delay),
            get_loss_category(loss),
            get_queue_category(queue),
            get_risk_category(risk)
        )

        neighbor_states.append(neighbor_state)

    return (
        int(current_node),
        int(destination),
        tuple(sorted(neighbor_states))
    )

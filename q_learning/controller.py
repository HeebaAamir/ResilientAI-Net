from pathlib import Path
import math

try:
    from .agent import QLearningAgent
    from .environment_fine_delay import (
        build_state,
        get_available_actions,
        get_link_info
    )
    from .q_table_storage import load_q_table, save_q_table
    from .rf_predictor_v3 import LinkRiskPredictorV3
except ImportError:
    from agent import QLearningAgent
    from environment_fine_delay import (
        build_state,
        get_available_actions,
        get_link_info
    )
    from q_table_storage import load_q_table, save_q_table
    from rf_predictor_v3 import LinkRiskPredictorV3

Q_LEARNING_DIR = Path(__file__).resolve().parent
PRETRAINED_Q_TABLE = Q_LEARNING_DIR / "q_table_real_data_fine_delay.json"
LIVE_Q_TABLE = Q_LEARNING_DIR / "q_table_live_metrics.json"


class RoutingController:
    """
    Handles Q-learning decisions and feedback from ns-3.

    It selects next-hop nodes, updates Q-values using feedback,
    and saves the learned Q-table.

    IMPORTANT:
    This controller uses direct link weights from the topology.
    It does not use Dijkstra's remaining route cost.
    """

    def __init__(
        self,
        epsilon=0.05,
        learning_rate=0.1,
        discount_factor=0.9,
        success_reward=20.0,
        forwarding_reward=0.0,
        failure_reward=-20.0,
        save_interval=50,
        rf_q_gap=0.16,
        use_rf=True
    ):

        # Create the Q-learning agent.
        self.agent = QLearningAgent(
            learning_rate=learning_rate,
            discount_factor=discount_factor
        )

        # Enable or disable Random Forest assistance explicitly.
        self.use_rf = bool(use_rf)
        self.rf_predictor = (
            LinkRiskPredictorV3() if self.use_rf else None
        )
        print(f"[RF-CONFIG] enabled={self.use_rf}")

        # Probability of selecting a random available action.
        self.epsilon = epsilon

        # Maximum Q-value difference for RF-assisted tie-breaking.
        self.rf_q_gap = rf_q_gap

        # Reward settings.
        self.success_reward = success_reward
        self.forwarding_reward = forwarding_reward
        self.failure_reward = failure_reward

        # Save the Q-table after this many learning updates.
        self.save_interval = save_interval

        # Stores decisions until feedback arrives from ns-3.
        self.pending_decisions = {}

        # Intermediate decisions awaiting their exact next-state observation.
        # Key: the original routing decision ID.
        self.awaiting_next_state = {}

        # Count the number of Q-learning updates.
        self.learning_updates = 0

        # Load previously trained Q-values, if available.
        if LIVE_Q_TABLE.exists():
            load_q_table(self.agent, LIVE_Q_TABLE)
        else:
            load_q_table(self.agent, PRETRAINED_Q_TABLE)

    def select_next_hop(self, request):
        """
        Process a routing request and select the next-hop node.

        The incoming request contains:
        - Current node
        - Destination
        - Available neighboring nodes

        The state builder uses direct topology weights.
        Any Dijkstra-derived path_cost in the request is ignored.
        """

        decision_id = int(request["decision_id"])
        previous_decision_id = int(
            request.get("previous_decision_id", 0)
        )
        current_node = int(request["current_node"])
        destination = int(request["destination"])
        neighbors = request["available_neighbors"]

        # Prevent duplicate decisions from overwriting old ones.
        if decision_id in self.pending_decisions:
            raise ValueError(
                f"Duplicate decision ID: {decision_id}"
            )

        if not isinstance(neighbors, list):
            raise ValueError(
                "available_neighbors must be a list"
            )

        # Build the Q-learning state from the available neighbors.
        # build_state obtains direct link weights from LINKS.
        state = build_state(
            current_node,
            destination,
            neighbors,
            include_metrics=True
        )

        valid_actions = get_available_actions(neighbors)

        # Complete an earlier transition if this node was reached
        # after a previous forwarding decision.
        self._complete_previous_transition(
            previous_decision_id,
            current_node,
            destination,
            state,
            valid_actions
        )

        if not valid_actions:
            print(
                f"[Q-LEARNING] No route at node {current_node}; "
                f"previous decision {previous_decision_id} "
                "completed as terminal failure."
            )
            return None

        if self.use_rf:
            # Collect Random Forest link-risk predictions.
            # RF assists Q-learning among candidates within rf_q_gap
            # of the best learned Q-value.
            self.last_link_risks = {}

            try:
                rf_time = float(request["simulation_time"])
                if not math.isfinite(rf_time) or rf_time < 0:
                    raise ValueError("Invalid simulation time")
            except (KeyError, TypeError, ValueError):
                rf_time = None

            if rf_time is not None:
                for neighbor in neighbors:
                    if not isinstance(neighbor, dict):
                        continue

                    try:
                        link_id = int(neighbor["link_id"])
                        delay_ms = float(neighbor["delay_ms"])
                        queue_occ = float(neighbor["queue_occupancy"])
                        weight = float(neighbor["weight"])

                        if not 0 <= link_id < 4294967295:
                            continue

                        if not all(math.isfinite(value) for value in (
                            delay_ms, queue_occ, weight
                        )):
                            continue

                        if queue_occ < 0 or weight < 0:
                            continue

                        risk = self.rf_predictor.predict(
                            link_id=link_id,
                            simulation_time=rf_time,
                            delay_ms=delay_ms,
                            queue_occ=queue_occ,
                            weight=weight
                        )

                        if math.isfinite(risk):
                            self.last_link_risks[link_id] = risk

                    except (KeyError, TypeError, ValueError, OverflowError):
                        continue

                if self.last_link_risks:
                    print(
                        f"[RF-OBSERVE] t={rf_time:.2f} "
                        f"link risks={self.last_link_risks}"
                    )
            else:
                print(
                    "[RF-OBSERVE] Missing or invalid simulation_time; "
                    "skipping RF predictions."
                )


        else:
            self.last_link_risks = {}
        # Map RF link-risk predictions to available next-hop actions.
        risk_by_action = {}

        for candidate in valid_actions:
            try:
                candidate_link_id, _ = get_link_info(
                    current_node,
                    candidate
                )

                if candidate_link_id in self.last_link_risks:
                    risk_by_action[candidate] = (
                        self.last_link_risks[candidate_link_id]
                    )

            except ValueError:
                continue

        # Select the next hop using Q-learning with RF-assisted
        # risk selection among actions with sufficiently close Q-values.
        action = self.agent.choose_action(
            state,
            valid_actions,
            self.epsilon,
            risk_by_action=risk_by_action,
            rf_q_gap=self.rf_q_gap if self.use_rf else 0.0
        )

        if action in risk_by_action:
            print(
                f"[RF-ROUTE] node={current_node} "
                f"selected_next_hop={action} "
                f"predicted_risk={risk_by_action[action]:.4f}"
            )

        # Obtain the actual direct link cost from the topology.
        # Do not use the incoming path_cost value from ns-3.
        link_id, link_weight = get_link_info(
            current_node,
            action
        )

        # Store only decisions for traffic that will send feedback.
        if request.get("track_feedback", False):
            self.pending_decisions[decision_id] = {
                "state": state,
                "action": action,
                "current_node": current_node,
                "destination": destination,
                "link_id": link_id,
                "link_weight": link_weight
            }

        return action

    def process_feedback(self, feedback):
        """
        Process feedback received from ns-3.

        delivered=True:
            Packet reached its final destination.

        delivered=False:
            Packet reached an intermediate node.
            This does NOT mean packet loss.
        """

        decision_id = int(feedback["decision_id"])

        # Find the original routing decision.
        decision = self.pending_decisions.get(decision_id)

        if decision is None:
            return {
                "ok": False,
                "message": f"Unknown decision ID: {decision_id}"
            }

        # Read and validate feedback fields.
        previous_node = int(feedback["previous_node"])
        selected_next_hop = int(feedback["selected_next_hop"])
        destination = int(feedback["destination"])
        delivered = feedback["delivered"]

        if not isinstance(delivered, bool):
            raise ValueError(
                "delivered must be a boolean"
            )

        if previous_node != decision["current_node"]:
            raise ValueError(
                "Previous node does not match decision"
            )

        if selected_next_hop != decision["action"]:
            raise ValueError(
                "Selected next hop does not match decision"
            )

        if destination != decision["destination"]:
            raise ValueError(
                "Destination does not match decision"
            )

        # Remove the pending decision after successful validation.
        self.pending_decisions.pop(decision_id)

        # Calculate the reward using the direct link cost.
        # This is independent of Dijkstra.
        link_cost = decision["link_weight"]

        if delivered:

            # Reward successful delivery and penalize link cost.
            reward = (
                self.success_reward
                + self.forwarding_reward
                - link_cost
            )

            # The destination is a terminal state.
            self._update_agent(
                state=decision["state"],
                action=decision["action"],
                reward=reward,
                next_state=None,
                next_valid_actions=[],
                done=True
            )

            return {
                "ok": True,
                "message": "Successful delivery; Q-table updated"
            }

        # The packet reached an intermediate node.
        # Wait for the next routing request to obtain its state.
        # Preserve the exact decision until its next state arrives.
        self.awaiting_next_state[decision_id] = decision

        return {
            "ok": True,
            "message": "Intermediate feedback received; awaiting next state"
        }

    def _complete_previous_transition(
        self,
        previous_decision_id,
        current_node,
        destination,
        next_state,
        next_valid_actions
    ):
        """Complete only the exact preceding routing decision."""

        if previous_decision_id == 0:
            return

        previous_decision = self.awaiting_next_state.get(
            previous_decision_id
        )

        if previous_decision is None:
            raise ValueError(
                f"Unknown previous decision ID: {previous_decision_id}"
            )

        if previous_decision["action"] != current_node:
            raise ValueError(
                "Previous decision next hop does not match "
                "the current node"
            )

        if previous_decision["destination"] != destination:
            raise ValueError(
                "Previous decision destination does not match"
            )

        # Remove only after validating the complete association.
        self.awaiting_next_state.pop(previous_decision_id)

        link_cost = previous_decision["link_weight"]
        reward = self.forwarding_reward - link_cost

        if not next_valid_actions:
            self._update_agent(
                state=previous_decision["state"],
                action=previous_decision["action"],
                reward=reward + self.failure_reward,
                next_state=None,
                next_valid_actions=[],
                done=True
            )
            return

        self._update_agent(
            state=previous_decision["state"],
            action=previous_decision["action"],
            reward=reward,
            next_state=next_state,
            next_valid_actions=next_valid_actions,
            done=False
        )

    def _update_agent(
        self,
        state,
        action,
        reward,
        next_state,
        next_valid_actions,
        done
    ):
        """Update the Q-value and periodically save the Q-table."""

        self.agent.update(
            state,
            action,
            reward,
            next_state,
            next_valid_actions,
            done
        )

        self.learning_updates += 1

        # Save learned values after every configured number of updates.
        if (
            self.save_interval > 0
            and self.learning_updates % self.save_interval == 0
        ):
            self.save()

    def set_epsilon(self, epsilon):
        """Change the exploration probability."""

        if not 0.0 <= epsilon <= 1.0:
            raise ValueError(
                "Epsilon must be between 0 and 1"
            )

        self.epsilon = epsilon

    def save(self):
        """Save the current Q-table to disk."""

        save_q_table(self.agent, LIVE_Q_TABLE)

    def get_statistics(self):
        """Return basic information about the controller."""

        return {
            "learned_states": len(self.agent.q_table),
            "learning_updates": self.learning_updates,
            "pending_decisions": len(self.pending_decisions),
            "awaiting_next_state": len(self.awaiting_next_state),
            "epsilon": self.epsilon
        }

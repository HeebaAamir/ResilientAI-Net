
import json
import os
import random
import socketserver

try:
    from .controller import RoutingController
except ImportError:
    from controller import RoutingController


# IP address and port used for communication with ns-3.
HOST = "127.0.0.1"
PORT = 5000


class RoutingRequestHandler(socketserver.StreamRequestHandler):
    """
    Handles messages received from the ns-3 C++ controller client.

    Messages are exchanged as newline-delimited JSON (NDJSON).
    The handler supports routing requests and packet feedback.
    """

    def handle(self):
        # Called automatically when ns-3 establishes a connection.
        print(f"ns-3 connected: {self.client_address}")

        # Keep reading messages until the connection is closed.
        for raw_message in self.rfile:
            is_feedback = False
            try:
                # Convert the received JSON message into a Python dictionary.
                message = json.loads(raw_message.decode("utf-8"))
                is_feedback = message.get("type") == "feedback"

                # A message without a type field is treated as a routing request.
                if "type" not in message:
                    self.handle_routing_request(message)

                # Feedback messages report whether a packet reached its next node.
                elif message["type"] == "feedback":
                    self.handle_feedback(message)

                else:
                    raise ValueError(
                        f"Unknown message type: {message['type']}"
                    )

            except (
                ValueError,
                KeyError,
                TypeError,
                json.JSONDecodeError
            ) as error:

                # Report invalid messages. Feedback is one-way, so never
                # send a response that could desynchronize the TCP stream.
                print(f"Request error: {error}")

                if not is_feedback:
                    self.send_json({
                        "error": str(error)
                    })

            except (BrokenPipeError, ConnectionResetError):
                # Stop processing if the other side disconnects unexpectedly.
                print("ns-3 connection closed.")
                break

        print(f"ns-3 disconnected: {self.client_address}")

    def handle_routing_request(self, request):
        """
        Receive a routing request and ask the Q-learning controller
        to select the best available next-hop node.
        """

        decision_id = request["decision_id"]

        # The controller constructs the state, selects an action,
        # and stores the decision for future feedback.
        next_hop = self.server.controller.select_next_hop(request)

        if next_hop is None:
            self.send_json({
                "decision_id": decision_id,
                "no_route": True
            })

            print(
                f"[NO ROUTE] Decision {decision_id}: "
                f"node {request['current_node']}"
            )
            return

        response = {
            "decision_id": decision_id,
            "next_hop": next_hop
        }

        self.send_json(response)

        print(
            f"Decision {decision_id}: "
            f"node {request['current_node']} -> {next_hop}"
        )

    def handle_feedback(self, feedback):
        """
        Process feedback received after a routing decision.

        delivered=True means the packet reached its destination.
        delivered=False means it reached an intermediate node.
        It does not necessarily mean packet loss.
        """

        # Pass the feedback to the controller to update the Q-table
        # or wait for the next routing state.
        result = self.server.controller.process_feedback(feedback)

        print(
            f"Feedback {feedback['decision_id']}: "
            f"{result['message']}"
        )


    def send_json(self, data):
        """Serialize a dictionary and send it as one JSON message."""

        # Append a newline so the receiver knows where the message ends.
        response = json.dumps(data) + "\n"

        self.wfile.write(response.encode("utf-8"))
        self.wfile.flush()


class RoutingTCPServer(socketserver.TCPServer):
    """
    TCP server that maintains one shared Q-learning controller.

    The controller is shared by all messages handled by this server.
    """

    # Allow the port to be reused after the server is stopped.
    allow_reuse_address = True

    def __init__(self, server_address, handler_class):
        super().__init__(server_address, handler_class)

        # Seed Python randomness for reproducible controlled experiments.
        seed_value = os.environ.get("RESILIENTAI_RANDOM_SEED")
        if seed_value is not None:
            random.seed(int(seed_value))
            print(f"[SERVER] Python random seed: {seed_value}")

        # Enable RF by default; allow controlled ablation through the environment.
        rf_setting = os.environ.get("RESILIENTAI_USE_RF", "1").strip().lower()
        if rf_setting not in {"1", "0", "true", "false", "yes", "no", "on", "off"}:
            raise ValueError(
                f"Invalid RESILIENTAI_USE_RF value: {rf_setting}"
            )
        use_rf = rf_setting in {"1", "true", "yes", "on"}
        print(f"[SERVER] Random Forest enabled: {use_rf}")

        # Create one controller for processing all routing requests
        # and feedback during the simulation.
        self.controller = RoutingController(use_rf=use_rf)


def main():
    """Initialize and run the Q-learning routing server."""

    # Create the TCP server and attach the request handler.
    server = RoutingTCPServer(
        (HOST, PORT),
        RoutingRequestHandler
    )

    print("=" * 45)
    print("Q-Learning Routing Server")
    print("=" * 45)
    print(f"Listening on {HOST}:{PORT}")
    print("Waiting for ns-3 connection...")
    print("Press Ctrl+C to stop the server.")

    try:
        # Keep the server running and process incoming messages.
        server.serve_forever()

    except KeyboardInterrupt:
        # Allow the user to stop the server using Ctrl+C.
        print("\nStopping routing server...")

    finally:
        # Print learning statistics before shutting down.
        print("===== FINAL Q-LEARNING STATISTICS =====")
        print(server.controller.get_statistics())

        # Save learned Q-values before shutting down.
        server.controller.save()

        # Release the TCP server resources.
        server.server_close()

        print("Q-table saved. Server stopped.")


if __name__ == "__main__":
    main()

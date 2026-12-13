import socket
import json

HOST = "127.0.0.1"
PORT = 5000

server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind((HOST, PORT))
server.listen(1)

print(f"Mock controller listening on {HOST}:{PORT}", flush=True)

while True:
    conn, addr = server.accept()
    print(f"Connected: {addr}", flush=True)

    with conn:
        buffer = b""

        while True:
            data = conn.recv(4096)
            if not data:
                break

            buffer += data

            while b"\n" in buffer:
                line, buffer = buffer.split(b"\n", 1)

                if not line.strip():
                    continue

                request = json.loads(line.decode())

                if request.get("type") == "feedback":
                    print(
                        f"FEEDBACK: decision={request['decision_id']} | "
                        f"{request['previous_node']} -> "
                        f"{request['selected_next_hop']} | "
                        f"destination={request['destination']} | "
                        f"delivered={request['delivered']}",
                        flush=True
                    )

                    response = json.dumps({
                        "type": "feedback_ack",
                        "ok": True
                    }) + "\n"
                    conn.sendall(response.encode())
                    continue

                decision_id = request["decision_id"]
                current = request["current_node"]
                destination = request["destination"]
                neighbors = request["available_neighbors"]

                # Destination-aware temporary heuristic.
                # This is NOT Q-learning.
                def score(n):
                    path_cost = n["path_cost"]
                    delay = n["delay_ms"]
                    loss = n["loss_rate"]
                    queue = n["queue_occupancy"]

                    delay = delay if delay >= 0 else 0
                    loss = loss if loss >= 0 else 0

                    return (
                        path_cost * 1000
                        + delay
                        + 100 * loss
                        + 2 * queue
                    )

                if not neighbors:
                    continue

                selected = min(neighbors, key=score)
                next_hop = selected["node_id"]

                print(
                    f"METRICS: node={current} -> {next_hop} | "
                    f"delay={selected['delay_ms']} ms | "
                    f"loss={selected['loss_rate']} | "
                    f"queue={selected['queue_occupancy']}",
                    flush=True
                )

                print(
                    f"Request: {current} -> {destination} | "
                    f"Candidates: {[n['node_id'] for n in neighbors]} | "
                    f"Selected: {next_hop}",
                    flush=True
                )

                response = json.dumps({
                    "next_hop": next_hop,
                    "decision_id": decision_id
                }) + "\n"
                conn.sendall(response.encode())

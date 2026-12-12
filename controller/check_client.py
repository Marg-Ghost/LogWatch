import json
import sqlite3
import socket

class LinkedList:
    def __init__(self):
        self.head = None

    def append(self, id, importance):
        new_node = Node(id, importance)
        if not self.head:
            self.head = new_node
            return

        self.head.append(new_node)

    def pop(self):
        if not self.head:
            return None

        popped_node = self.head
        self.head = self.head.next
        return popped_node

    def remove_node(self, node_to_remove):
        if not self.head:
            return

        if self.head == node_to_remove:
            self.head = self.head.next
            return
        else:
            self.head.remove_node(node_to_remove)

    def sort_by_importance(self) -> 'LinkedList':
        sorted_list = LinkedList()
        while self.head:
            highest_node = self.get_highest_importance_node()
            sorted_list.append(highest_node.id, highest_node.importance)
            self.remove_node(highest_node)
        return sorted_list


    def get_highest_importance_node(self) -> 'Node':
        if not self.head:
            return None
        highest_node = self.head
        current = self.head.next
        while current:
            if current.importance > highest_node.importance:
                highest_node = current
            current = current.next
        return highest_node

class Node:
    def __init__(self, id, importance):
        self.id = id
        self.importance = importance
        self.next = None

    def append(self, new_node):
        if not self.next:
            self.next = new_node
        else:
            self.next.append(new_node)

    def remove_node(self, node_to_remove):
        if self.next == node_to_remove:
            self.next = self.next.next
        elif self.next:
            self.next.remove_node(node_to_remove)

    def get_highest_importance_node(self, highest, highest_node) -> 'Node':
        if self.importance == 5:
            return self
        
        if self.importance == highest:
            return highest_node

        if self.importance > highest:
            highest = self.importance
            highest_node = self

        if self.next:
            return self.next.get_highest_importance_node(highest, highest_node)
        else:
            return highest_node
"""
Request-types to cpp-Server:
vgl. Requesttypes : docs/Server_to_Docker.md
- 1 = quickchecks every container for errors and sends back the result to the database
- 2 = check if all server running are in the database
"""
HOST = "127.0.0.1"
PORT = 9876
MAX_RESPONSE_SIZE = 65536

def _send_request(payload):
    json_payload = json.dumps(payload).encode("utf-8") + b"\n"
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as connection:
        connection.settimeout(10)
        connection.connect((HOST, PORT))
        connection.sendall(json_payload)

        response = bytearray()
        while b"\n" not in response:
            chunk = connection.recv(4096)
            if not chunk:
                break
            response.extend(chunk)
            if len(response) > MAX_RESPONSE_SIZE:
                raise ValueError("C++ server response is too large")

    if not response.endswith(b"\n"):
        raise ValueError("C++ server closed the connection without a complete response")
    return json.loads(response.decode("utf-8").splitlines()[0])

def request_container_check(container_id):
    if isinstance(container_id, bool) or not isinstance(container_id, int) or container_id <= 0:
        raise ValueError("Container id must be a positive integer")

    response = _send_request({"id": container_id, "type": 1})
    if not isinstance(response, dict) or response.get("id") != container_id or response.get("type") != 1:
        raise ValueError("C++ server returned a response for a different request")
    if not response.get("ok"):
        raise RuntimeError(response.get("error") or "C++ container check failed")
    if response.get("return_code") not in (0, 1):
        raise ValueError("C++ server returned an invalid container-check result")
    return response

def reqeust_type_1():
    from data.get_data import get_database_path

    connection = sqlite3.connect(get_database_path())
    try:
        server_intel = connection.execute(
            "SELECT id, importance FROM database_deamon"
        ).fetchall()
    finally:
        connection.close()

    linked_list = LinkedList()
    for server in server_intel:
        linked_list.append(server[0], server[1])
    linked_list = linked_list.sort_by_importance()

    results = []
    current = linked_list.head
    while current is not None:
        results.append(_send_request({"id": current.id, "type": 1}))
        current = current.next
    return results

def reqeust_type_2():
    return _send_request({"id": 0, "type": 2})
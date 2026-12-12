import json
from pathlib import Path


DATA_DIRECTORY = Path(__file__).resolve().parent


def _load_seed_file(filename):
    path = DATA_DIRECTORY / filename
    if not path.is_file():
        return [], []
    with path.open(encoding="utf-8") as source:
        data = json.load(source)
    if not isinstance(data, list) or len(data) != 2:
        raise ValueError(f"Invalid RAG seed file: {filename}")
    documents, identifiers = data
    if not isinstance(documents, list) or not isinstance(identifiers, list) or len(documents) != len(identifiers):
        raise ValueError(f"Invalid RAG seed entries: {filename}")
    if not all(isinstance(item, str) for item in documents + identifiers):
        raise ValueError(f"RAG seed entries must be strings: {filename}")
    return documents, identifiers


def _get_collections():
    import chromadb

    client = chromadb.PersistentClient(path=str(DATA_DIRECTORY / "croma_db"))
    error_collection = client.get_or_create_collection("error_messages_and_solutions")
    intel_collection = client.get_or_create_collection("general_intel")
    for collection, filename in (
        (error_collection, "error_messages_and_solution.json"),
        (intel_collection, "general_intel.json"),
    ):
        documents, identifiers = _load_seed_file(filename)
        if documents:
            collection.upsert(documents=documents, ids=identifiers)
    return error_collection, intel_collection


def retrieve_context(query):
    if not isinstance(query, str) or not query.strip():
        return []

    error_collection, intel_collection = _get_collections()
    retrieved = []
    for label, collection, result_count in (
        ("Known error solution", error_collection, 2),
        ("General operations guidance", intel_collection, 3),
    ):
        count = collection.count()
        if count == 0:
            continue
        results = collection.query(query_texts=[query], n_results=min(result_count, count))
        documents = results.get("documents", [[]])[0]
        retrieved.extend(f"{label}: {document}" for document in documents if document)
    return retrieved


def get_general_intel(collection_type, data):
    if collection_type not in (1, 2):
        raise ValueError("RAG collection type must be 1 or 2")
    context = retrieve_context(data)
    label = "Known error solution:" if collection_type == 1 else "General operations guidance:"
    return [item.removeprefix(label).strip() for item in context if item.startswith(label)]
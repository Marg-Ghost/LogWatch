#!/usr/bin/env bash
set -Eeuo pipefail

usage() {
    printf 'Usage: bash start.sh <ollama|gemini>\n' >&2
    exit 2
}

[[ $# -eq 1 ]] || usage
provider="$1"
case "$provider" in
    ollama|gemini) ;;
    *) usage ;;
esac

cd "$(dirname "${BASH_SOURCE[0]}")"
if ! command -v docker >/dev/null 2>&1 || ! docker compose version >/dev/null 2>&1; then
    printf 'Docker with the Compose plugin is required.\n' >&2
    exit 1
fi

if [[ "$provider" == "ollama" ]]; then
    export AI_PROVIDER=ollama
    export OLLAMA_MODEL="${OLLAMA_MODEL:-llama3.1}"

    docker compose --profile ollama up -d ollama
    ollama_ready=false
    for ((attempt = 0; attempt < 60; attempt++)); do
        if docker compose --profile ollama exec -T ollama ollama list >/dev/null 2>&1; then
            ollama_ready=true
            break
        fi
        sleep 2
    done
    if [[ "$ollama_ready" != true ]]; then
        printf 'Ollama did not become ready; inspect it with docker compose --profile ollama logs ollama.\n' >&2
        exit 1
    fi

    docker compose --profile ollama exec -T ollama ollama pull "$OLLAMA_MODEL"
    docker compose --profile ollama up --build -d logwatch
    printf 'LogWatch is running with Ollama model %s.\n' "$OLLAMA_MODEL"
else
    export AI_PROVIDER=gemini
    ollama_containers="$(docker compose --profile ollama ps -q ollama)"
    if [[ -n "$ollama_containers" ]]; then
        docker compose --profile ollama stop ollama
    fi
    docker compose up --build -d logwatch
    printf 'LogWatch is running with Gemini.\n'
fi
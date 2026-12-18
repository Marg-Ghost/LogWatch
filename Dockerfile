FROM python:3.12-slim-bookworm AS checker-build

RUN apt-get update \
    && apt-get install -y --no-install-recommends build-essential cmake libsqlite3-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY check_client/ ./check_client/
RUN cmake -S check_client -B /build \
        -DCMAKE_BUILD_TYPE=Release \
        -DLOGWATCH_DATABASE_PATH=/data/Docker.db \
    && cmake --build /build --parallel \
    && ctest --test-dir /build --output-on-failure

FROM python:3.12-slim-bookworm

RUN apt-get update \
    && apt-get install -y --no-install-recommends docker.io libsqlite3-0 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY requirements.txt ./requirements.txt
COPY ai/requirements.txt ./ai/requirements.txt
RUN python -m pip install --no-cache-dir -r requirements.txt

COPY . .
COPY --from=checker-build /build/untitled1 /usr/local/bin/logwatch-checker
RUN mkdir -p /data

ENV LOGWATCH_DATABASE_PATH=/data/Docker.db \
    PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1

EXPOSE 9000
ENTRYPOINT ["bash", "/app/docker-entrypoint.sh"]
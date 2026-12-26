FROM ubuntu:24.04 AS builder
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    clang xz-utils libargon2-dev libcurl4-openssl-dev libssl-dev ca-certificates \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
ENV YAZA_RT_V1_PROCESS_LIMIT_BYTES=68719476736 \
    YAZA_RT_V1_MAX_LIST_VECTOR_BYTES=68719476736 \
    YAZA_RT_V1_MAX_LIST_ITEMS=134217728
RUN sh scripts/build-host.sh

FROM ubuntu:24.04 AS runtime
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    clang libargon2-dev libcurl4-openssl-dev libssl-dev ca-certificates nodejs \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=builder /src/build/yaza-llvm /usr/local/bin/yaza-llvm
COPY --from=builder /src/build/yazabase-cli /usr/local/bin/yazabase-cli
RUN ln -sf /usr/local/bin/yaza-llvm /usr/local/bin/yaza && \
    ln -sf /usr/local/bin/yazabase-cli /usr/local/bin/yazabase
COPY --from=builder /src/std /usr/local/share/yaza/std
COPY --from=builder /src/runtime /usr/local/share/yaza/runtime
COPY --from=builder /src/templates /usr/local/share/yaza/templates
COPY --from=builder /src/tools /usr/local/share/yaza/tools
ENV YAZA_STDLIB_DIR=/usr/local/share/yaza/std \
    YAZA_RUNTIME_DIR=/usr/local/share/yaza/runtime \
    YAZA_TEMPLATE_DIR=/usr/local/share/yaza/templates
ENTRYPOINT ["yaza"]

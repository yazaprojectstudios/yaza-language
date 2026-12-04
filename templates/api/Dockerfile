# Multi-stage YAZA Production API container (Native LLVM binary + YazaBase SQL storage)
FROM debian:bookworm-slim AS runtime
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates libargon2-1 curl && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY {{project_name}} /app/{{project_name}}
COPY yaza.toml /app/yaza.toml
RUN mkdir -p /app/data /app/uploads && chmod 700 /app/data /app/uploads
EXPOSE 8080
ENV YAZA_ENV=production
ENV YAZABASE_DATA_DIR=/app/data
ENV YAZA_UPLOADS_DIR=/app/uploads
CMD ["/app/{{project_name}}"]

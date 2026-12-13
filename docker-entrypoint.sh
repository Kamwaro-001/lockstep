#!/bin/sh
set -u

if [ -z "${REDIS_TLS_HOST:-}" ]; then
    exec "$@"
fi

case "$REDIS_TLS_HOST" in
    *[!A-Za-z0-9.-]*|.*|*.)
        echo "REDIS_TLS_HOST must be a DNS hostname" >&2
        exit 1
        ;;
esac

redis_tls_port=${REDIS_TLS_PORT:-6379}
case "$redis_tls_port" in
    ''|*[!0-9]*)
        echo "REDIS_TLS_PORT must be a numeric TCP port" >&2
        exit 1
        ;;
esac
if [ "$redis_tls_port" -lt 1 ] || [ "$redis_tls_port" -gt 65535 ]; then
    echo "REDIS_TLS_PORT must be between 1 and 65535" >&2
    exit 1
fi

cat > /tmp/redis-stunnel.conf <<EOF
client = yes
foreground = yes
CAfile = /etc/ssl/certs/ca-certificates.crt
verifyChain = yes
debug = notice

[redis]
accept = 127.0.0.1:6380
connect = ${REDIS_TLS_HOST}:${redis_tls_port}
checkHost = ${REDIS_TLS_HOST}
EOF

stunnel4 /tmp/redis-stunnel.conf &
tunnel_pid=$!
export REDIS_HOST=127.0.0.1
export REDIS_PORT=6380

"$@" &
app_pid=$!

stop_children() {
    kill -TERM "$app_pid" "$tunnel_pid" 2>/dev/null || true
    wait "$app_pid" 2>/dev/null || true
    wait "$tunnel_pid" 2>/dev/null || true
}
trap stop_children TERM INT

wait "$app_pid"
app_status=$?
stop_children
exit "$app_status"

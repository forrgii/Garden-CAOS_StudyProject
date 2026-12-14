#!/bin/bash
#
# run.sh — запуск имитационной модели «Умные цветы» (UDP).
#
# Использование:
#   ./run.sh [port]
#
# По умолчанию port = 8080.
# Логи пишутся в папку logs/.
#

set -u

PORT=${1:-8080}
LOGDIR="logs"
mkdir -p "$LOGDIR"

echo "=== Умные цветы (UDP), порт $PORT ==="
echo "Логи: $LOGDIR/"
echo ""

# ---- Сервер ----
./server "$PORT" > "$LOGDIR/server.log" 2>&1 &
SERVER_PID=$!
sleep 1

if ! kill -0 $SERVER_PID 2>/dev/null; then
    echo "Ошибка: сервер не запустился. См. $LOGDIR/server.log"
    exit 1
fi
echo "[RUN] Сервер запущен (PID $SERVER_PID)"

# ---- Садовники ----
./client 127.0.0.1 "$PORT" gardener 1 > "$LOGDIR/gardener1.log" 2>&1 &
G1=$!
./client 127.0.0.1 "$PORT" gardener 2 > "$LOGDIR/gardener2.log" 2>&1 &
G2=$!
sleep 1
echo "[RUN] Садовники запущены"

# ---- Цветы ----
./client 127.0.0.1 "$PORT" flower 1 > "$LOGDIR/flower1.log" 2>&1 &
F1=$!
./client 127.0.0.1 "$PORT" flower 2 > "$LOGDIR/flower2.log" 2>&1 &
F2=$!
./client 127.0.0.1 "$PORT" flower 3 > "$LOGDIR/flower3.log" 2>&1 &
F3=$!
sleep 1
echo "[RUN] Цветы запущены"

# ---- Наблюдатели ----
./client 127.0.0.1 "$PORT" observer > "$LOGDIR/observer1.log" 2>&1 &
O1=$!
./client 127.0.0.1 "$PORT" observer > "$LOGDIR/observer2.log" 2>&1 &
O2=$!
sleep 1
echo "[RUN] Наблюдатели запущены"

echo ""
echo "Все процессы работают."
echo "Логи:"
echo "  $LOGDIR/server.log"
echo "  $LOGDIR/flower*.log"
echo "  $LOGDIR/gardener*.log"
echo "  $LOGDIR/observer*.log"
echo ""
echo "Наблюдение в реальном времени:"
echo "  tail -f $LOGDIR/*.log"
echo ""
echo "Нажмите Ctrl+C для корректной остановки (SHUTDOWN всем клиентам)."
echo ""

cleanup() {
    echo ""
    echo "[RUN] SIGINT серверу..."
    kill -INT $SERVER_PID 2>/dev/null
    # Дать время на рассылку SHUTDOWN и завершение клиентов
    sleep 3
    # На всякий случай добиваем оставшихся
    for pid in $G1 $G2 $F1 $F2 $F3 $O1 $O2; do
        kill $pid 2>/dev/null
    done
    wait 2>/dev/null
    echo "[RUN] Все процессы остановлены."
    exit 0
}

trap cleanup INT TERM

wait $SERVER_PID
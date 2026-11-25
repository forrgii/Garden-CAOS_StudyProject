#!/bin/bash

echo "Запуск сервера..."
./server &
SERVER_PID=$!
sleep 1

echo "Запуск цветов и садовников..."
./client flower 1 &
./client flower 2 &
./client gardener 1 &

echo "Запуск наблюдателей..."
./client observer 1 &
./client observer 2 & # Подключаем второго наблюдателя для 8 баллов!

# Корректное завершение по Ctrl+C
trap "echo -e '\nОстановка...'; kill $SERVER_PID; pkill -f './client'; exit 0" SIGINT SIGTERM
wait $SERVER_PID
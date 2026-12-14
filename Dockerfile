FROM gcc:13

WORKDIR /app

COPY backend/ ./backend/
COPY frontend/ ./frontend/

WORKDIR /app/backend

RUN gcc -O2 -o server server.c sqlite3.c -lpthread -ldl -lm

EXPOSE 10000

CMD ["./server"]

// These must be defined before ANY Windows header to prevent conflicts
// with raylib symbols (Rectangle, CloseWindow, ShowCursor, DrawText).
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#define NOUSER

#include <winsock2.h>   // must come before windows.h (which raylib.h may include)
#include <ws2tcpip.h>
#include <cstring>
#include <cstdio>
#include <cstdint>

#undef NOGDI    // restore so raylib can use GDI internally if needed
#undef NOUSER

#include "raylib.h"

#pragma comment(lib, "ws2_32.lib")

#define PORT        12345
#define SCREEN_W    800
#define SCREEN_H    600

// ── Shared structs ─────────────────────────────────────────────────────────────

struct Ball {
    float x, y;
    float speedX, speedY;
    float radius;
};

struct Paddle {
    float x, y;
    float width, height;
    float speed;
};

// Network packets (pragma pack avoids platform padding differences)
#pragma pack(push, 1)
struct GameState {          // server → client, every frame
    float ballX, ballY;
    float leftPaddleY, rightPaddleY;
    int   leftScore, rightScore;
};

struct ClientInput {        // client → server, every frame
    uint8_t upPressed;
    uint8_t downPressed;
};
#pragma pack(pop)

// ── Helpers ────────────────────────────────────────────────────────────────────

static void setNonBlocking(SOCKET s) {
    u_long mode = 1;
    ioctlsocket(s, FIONBIO, &mode);
}

static void setNoDelay(SOCKET s) {
    int flag = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&flag, sizeof(flag));
}

// Send exactly `len` bytes; returns false on unrecoverable error.
static bool sendAll(SOCKET s, const void* buf, int len) {
    const char* ptr = (const char*)buf;
    int remaining = len;
    while (remaining > 0) {
        int sent = send(s, ptr, remaining, 0);
        if (sent == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK) continue; // spin until sent
            return false;
        }
        ptr      += sent;
        remaining -= sent;
    }
    return true;
}

// ── Server ─────────────────────────────────────────────────────────────────────

int runServer() {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) return 1;

    SOCKET listenSock = socket(AF_INET, SOCK_STREAM, 0);
    if (listenSock == INVALID_SOCKET) { WSACleanup(); return 1; }

    int opt = 1;
    setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, (char*)&opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons(PORT);

    if (bind(listenSock, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR ||
        listen(listenSock, 1)                            == SOCKET_ERROR) {
        closesocket(listenSock); WSACleanup(); return 1;
    }
    setNonBlocking(listenSock);

    // ── Game objects ──────────────────────────────────────────────────────────
    Ball ball{ SCREEN_W/2.0f, SCREEN_H/2.0f, 300.0f, 300.0f, 10.0f };

    Paddle left{  50.0f,                    SCREEN_H/2.0f - 50.0f, 20.0f, 100.0f, 400.0f };
    Paddle right{ SCREEN_W - 50.0f - 20.0f, SCREEN_H/2.0f - 50.0f, 20.0f, 100.0f, 400.0f };

    int leftScore = 0, rightScore = 0;

    SOCKET clientSock = INVALID_SOCKET;
    ClientInput clientInput{};

    // Buffer for assembling a complete ClientInput from partial TCP reads
    char inputBuf[sizeof(ClientInput)];
    int  inputOffset = 0;

    InitWindow(SCREEN_W, SCREEN_H, "Pong - Server  [W/S = your paddle]  Waiting for client...");
    SetTargetFPS(60);

    while (!WindowShouldClose()) {
        float dt = GetFrameTime();

        // ── Accept new client ─────────────────────────────────────────────────
        if (clientSock == INVALID_SOCKET) {
            SOCKET s = accept(listenSock, nullptr, nullptr);
            if (s != INVALID_SOCKET) {
                clientSock  = s;
                inputOffset = 0;
                setNonBlocking(clientSock);
                setNoDelay(clientSock);
                SetWindowTitle("Pong - Server  [W/S = your paddle]  Client connected");
            }
        }

        // ── Receive client input (handle partial reads) ───────────────────────
        if (clientSock != INVALID_SOCKET) {
            int n = recv(clientSock,
                         inputBuf + inputOffset,
                         (int)(sizeof(ClientInput) - inputOffset), 0);
            if (n > 0) {
                inputOffset += n;
                if (inputOffset == (int)sizeof(ClientInput)) {
                    memcpy(&clientInput, inputBuf, sizeof(ClientInput));
                    inputOffset = 0;
                }
            } else if (n == 0 ||
                       (n == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK)) {
                closesocket(clientSock);
                clientSock  = INVALID_SOCKET;
                clientInput = {};
                inputOffset = 0;
                SetWindowTitle("Pong - Server  [W/S = your paddle]  Waiting for client...");
            }
        }

        // ── Left paddle (server player: W / S) ───────────────────────────────
        if (IsKeyDown(KEY_W) && left.y > 0)
            left.y -= left.speed * dt;
        if (IsKeyDown(KEY_S) && left.y < SCREEN_H - left.height)
            left.y += left.speed * dt;

        // ── Right paddle (client player: UP / DOWN, received over network) ───
        if (clientInput.upPressed   && right.y > 0)
            right.y -= right.speed * dt;
        if (clientInput.downPressed && right.y < SCREEN_H - right.height)
            right.y += right.speed * dt;

        // ── Ball physics ──────────────────────────────────────────────────────
        ball.x += ball.speedX * dt;
        ball.y += ball.speedY * dt;

        if (ball.y + ball.radius > SCREEN_H || ball.y - ball.radius < 0)
            ball.speedY = -ball.speedY;

        Rectangle leftRec  = { left.x,  left.y,  left.width,  left.height  };
        Rectangle rightRec = { right.x, right.y, right.width, right.height };

        if (CheckCollisionCircleRec({ ball.x, ball.y }, ball.radius, leftRec)  ||
            CheckCollisionCircleRec({ ball.x, ball.y }, ball.radius, rightRec))
            ball.speedX = -ball.speedX;

        if (ball.x < 0) {
            rightScore++;
            ball.x = SCREEN_W/2; ball.y = SCREEN_H/2; ball.speedX =  300;
        }
        if (ball.x > SCREEN_W) {
            leftScore++;
            ball.x = SCREEN_W/2; ball.y = SCREEN_H/2; ball.speedX = -300;
        }

        // ── Send game state to client ─────────────────────────────────────────
        if (clientSock != INVALID_SOCKET) {
            GameState gs{ ball.x, ball.y, left.y, right.y, leftScore, rightScore };
            if (!sendAll(clientSock, &gs, sizeof(gs))) {
                closesocket(clientSock);
                clientSock  = INVALID_SOCKET;
                clientInput = {};
                SetWindowTitle("Pong - Server  [W/S = your paddle]  Waiting for client...");
            }
        }

        // ── Draw ──────────────────────────────────────────────────────────────
        BeginDrawing();
        ClearBackground(BLACK);
        DrawLine(SCREEN_W/2, 0, SCREEN_W/2, SCREEN_H, GRAY);
        DrawCircle((int)ball.x, (int)ball.y, ball.radius, WHITE);
        DrawRectangleRec(leftRec,  WHITE);
        DrawRectangleRec(rightRec, WHITE);
        DrawText(TextFormat("%i", leftScore),  SCREEN_W/4,     20, 40, WHITE);
        DrawText(TextFormat("%i", rightScore), 3*SCREEN_W/4,   20, 40, WHITE);
        if (clientSock == INVALID_SOCKET)
            DrawText("Waiting for client...", SCREEN_W/2 - 140, SCREEN_H/2 - 10, 20, YELLOW);
        EndDrawing();
    }

    if (clientSock != INVALID_SOCKET) closesocket(clientSock);
    closesocket(listenSock);
    WSACleanup();
    CloseWindow();
    return 0;
}

// ── Client ─────────────────────────────────────────────────────────────────────

int runClient(const char* serverIP) {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) return 1;

    SOCKET sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock == INVALID_SOCKET) { WSACleanup(); return 1; }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(PORT);
    if (inet_pton(AF_INET, serverIP, &addr.sin_addr) != 1) {
        fprintf(stderr, "Invalid server IP: %s\n", serverIP);
        closesocket(sock); WSACleanup(); return 1;
    }

    if (connect(sock, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        fprintf(stderr, "Could not connect to %s:%d\n", serverIP, PORT);
        closesocket(sock); WSACleanup(); return 1;
    }
    setNonBlocking(sock);
    setNoDelay(sock);

    // ── Last known game state (shown until first packet arrives) ──────────────
    GameState state{ SCREEN_W/2.0f, SCREEN_H/2.0f,
                     SCREEN_H/2.0f - 50.0f, SCREEN_H/2.0f - 50.0f, 0, 0 };

    // Buffer for assembling a complete GameState from partial TCP reads
    char stateBuf[sizeof(GameState)];
    int  stateOffset = 0;

    char titleBuf[128];
    snprintf(titleBuf, sizeof(titleBuf),
             "Pong - Client  [UP/DOWN = your paddle]  Server: %s", serverIP);

    InitWindow(SCREEN_W, SCREEN_H, titleBuf);
    SetTargetFPS(60);

    bool connected = true;

    while (!WindowShouldClose() && connected) {
        // ── Send input ────────────────────────────────────────────────────────
        ClientInput input{
            (uint8_t)(IsKeyDown(KEY_UP)   ? 1 : 0),
            (uint8_t)(IsKeyDown(KEY_DOWN) ? 1 : 0)
        };
        if (!sendAll(sock, &input, sizeof(input))) {
            connected = false; break;
        }

        // ── Receive game state (handle partial reads) ─────────────────────────
        int n = recv(sock,
                     stateBuf + stateOffset,
                     (int)(sizeof(GameState) - stateOffset), 0);
        if (n > 0) {
            stateOffset += n;
            if (stateOffset == (int)sizeof(GameState)) {
                memcpy(&state, stateBuf, sizeof(GameState));
                stateOffset = 0;
            }
        } else if (n == 0 ||
                   (n == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK)) {
            connected = false; break;
        }

        // ── Draw ──────────────────────────────────────────────────────────────
        Rectangle leftRec  = { 50.0f,                     state.leftPaddleY,  20.0f, 100.0f };
        Rectangle rightRec = { SCREEN_W - 50.0f - 20.0f,  state.rightPaddleY, 20.0f, 100.0f };

        BeginDrawing();
        ClearBackground(BLACK);
        DrawLine(SCREEN_W/2, 0, SCREEN_W/2, SCREEN_H, GRAY);
        DrawCircle((int)state.ballX, (int)state.ballY, 10, WHITE);
        DrawRectangleRec(leftRec,  WHITE);
        DrawRectangleRec(rightRec, WHITE);
        DrawText(TextFormat("%i", state.leftScore),  SCREEN_W/4,   20, 40, WHITE);
        DrawText(TextFormat("%i", state.rightScore), 3*SCREEN_W/4, 20, 40, WHITE);
        EndDrawing();
    }

    if (!connected)
        fprintf(stderr, "Disconnected from server.\n");

    closesocket(sock);
    WSACleanup();
    CloseWindow();
    return 0;
}

// ── Entry point ────────────────────────────────────────────────────────────────

int main(int argc, char* argv[]) {
    // Usage:
    //   pong.exe               → server mode  (left paddle: W / S)
    //   pong.exe <server_ip>   → client mode  (right paddle: UP / DOWN)
    if (argc >= 2)
        return runClient(argv[1]);
    return runServer();
}

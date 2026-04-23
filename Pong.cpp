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

struct AuthRequest {            // client → server, once at connect
    char username[32];
    char password[32];
};

struct AuthResponse {           // server → client, once after AuthRequest
    uint8_t accepted;           // 1 = ok, 0 = rejected
    char    token[16];          // session token (hex string, meaningful only if accepted)
};

struct GameState {              // server → client, every frame
    float   ballX, ballY;
    float   leftPaddleY, rightPaddleY;
    int     leftScore, rightScore;
    uint8_t colorIndex;
};

struct ClientInput {            // client → server, every frame
    uint8_t upPressed;
    uint8_t downPressed;
};

#pragma pack(pop)

// ── Color palette ──────────────────────────────────────────────────────────────

static Color getPongColor(uint8_t idx) {
    static const Color palette[] = {
        WHITE, RED, GREEN, BLUE, YELLOW, ORANGE, PURPLE, PINK, SKYBLUE, LIME
    };
    return palette[idx % (sizeof(palette) / sizeof(palette[0]))];
}

// ── Auth helpers ───────────────────────────────────────────────────────────────

// Hardcoded user table (username / password).
// In a real application these would be stored as salted hashes.
struct UserRecord { const char* username; const char* password; };
static const UserRecord USERS[] = {
    { "player1", "pass123" },
    { "player2", "pass456" },
};

static bool validateCredentials(const char* username, const char* password) {
    for (const auto& u : USERS)
        if (strncmp(username, u.username, 32) == 0 &&
            strncmp(password, u.password, 32) == 0)
            return true;
    return false;
}

// Deterministic session token: LCG seeded from username + server secret.
// Produces a 16-character lowercase hex string (8 pseudo-random bytes).
static void generateToken(const char* username, char token[16]) {
    // Mix username bytes into a seed
    unsigned seed = 0x517A9Bu;
    for (int i = 0; username[i] && i < 32; i++)
        seed = seed * 31u + (unsigned char)username[i];
    // Mix in server secret
    const char* secret = "Pong$Srv!";
    for (int i = 0; secret[i]; i++)
        seed = seed * 31u + (unsigned char)secret[i];

    const char* hex = "0123456789abcdef";
    for (int i = 0; i < 8; i++) {
        seed = seed * 1664525u + 1013904223u;   // LCG step
        token[i * 2]     = hex[(seed >> 4) & 0xf];
        token[i * 2 + 1] = hex[ seed       & 0xf];
    }
}

// ── Network helpers ────────────────────────────────────────────────────────────

static void setNonBlocking(SOCKET s) {
    u_long mode = 1;
    ioctlsocket(s, FIONBIO, &mode);
}

static void setNoDelay(SOCKET s) {
    int flag = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&flag, sizeof(flag));
}

// Send exactly `len` bytes (blocking spin — used for both blocking and
// non-blocking sockets; WSAEWOULDBLOCK just retries).
static bool sendAll(SOCKET s, const void* buf, int len) {
    const char* ptr = (const char*)buf;
    int remaining = len;
    while (remaining > 0) {
        int sent = send(s, ptr, remaining, 0);
        if (sent == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) continue;
            return false;
        }
        ptr       += sent;
        remaining -= sent;
    }
    return true;
}

// Receive exactly `len` bytes (blocking — only used during the auth handshake
// while the socket is still in blocking mode).
static bool recvAll(SOCKET s, void* buf, int len) {
    char* ptr = (char*)buf;
    int remaining = len;
    while (remaining > 0) {
        int n = recv(s, ptr, remaining, 0);
        if (n <= 0) return false;
        ptr       += n;
        remaining -= n;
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

    int     leftScore = 0, rightScore = 0;
    uint8_t colorIndex = 0;

    // ── Client connection state ───────────────────────────────────────────────
    // CP_NONE     : no socket
    // CP_AUTH     : TCP connected, waiting for AuthRequest
    // CP_PLAYING  : authenticated, game running
    enum ClientPhase { CP_NONE, CP_AUTH, CP_PLAYING } clientPhase = CP_NONE;

    SOCKET      clientSock  = INVALID_SOCKET;
    ClientInput clientInput{};
    char        clientToken[17]{};  // 16 hex chars + null terminator (for display)

    // Partial-read buffers
    char authBuf  [sizeof(AuthRequest)];  int authOffset   = 0;
    char inputBuf [sizeof(ClientInput)];  int inputOffset  = 0;

    InitWindow(SCREEN_W, SCREEN_H, "Pong - Server  [W/S = your paddle]  Waiting for client...");
    SetTargetFPS(60);

    // Rectangles declared outside loop (used in both physics and draw)
    Rectangle leftRec{}, rightRec{};

    while (!WindowShouldClose()) {
        float dt = GetFrameTime();

        // ── Step 1: Accept new TCP connection ─────────────────────────────────
        if (clientPhase == CP_NONE) {
            SOCKET s = accept(listenSock, nullptr, nullptr);
            if (s != INVALID_SOCKET) {
                clientSock  = s;
                clientPhase = CP_AUTH;
                authOffset  = 0;
                setNonBlocking(clientSock);
                setNoDelay(clientSock);
                SetWindowTitle("Pong - Server  [W/S = your paddle]  Authenticating...");
            }
        }

        // ── Step 2: Auth handshake — accumulate AuthRequest, send AuthResponse ─
        if (clientPhase == CP_AUTH) {
            int n = recv(clientSock,
                         authBuf + authOffset,
                         (int)(sizeof(AuthRequest) - authOffset), 0);
            if (n > 0) {
                authOffset += n;
                if (authOffset == (int)sizeof(AuthRequest)) {
                    // Full packet received — validate
                    AuthRequest req{};
                    memcpy(&req, authBuf, sizeof(req));
                    req.username[31] = '\0';
                    req.password[31] = '\0';

                    AuthResponse resp{};
                    if (validateCredentials(req.username, req.password)) {
                        resp.accepted = 1;
                        generateToken(req.username, resp.token);
                        memcpy(clientToken, resp.token, 16);
                        clientToken[16] = '\0';
                    }

                    sendAll(clientSock, &resp, sizeof(resp));

                    if (resp.accepted) {
                        clientPhase = CP_PLAYING;
                        inputOffset = 0;
                        clientInput = {};
                        char title[128];
                        snprintf(title, sizeof(title),
                                 "Pong - Server  [W/S]  User: %.31s  Token: %.16s",
                                 req.username, clientToken);
                        SetWindowTitle(title);
                    } else {
                        fprintf(stderr, "Auth failed for user '%.31s'\n", req.username);
                        closesocket(clientSock);
                        clientSock  = INVALID_SOCKET;
                        clientPhase = CP_NONE;
                        SetWindowTitle("Pong - Server  [W/S = your paddle]  Auth failed — Waiting...");
                    }
                }
            } else if (n == 0 ||
                       (n == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK)) {
                closesocket(clientSock);
                clientSock  = INVALID_SOCKET;
                clientPhase = CP_NONE;
                SetWindowTitle("Pong - Server  [W/S = your paddle]  Waiting for client...");
            }
        }

        // ── Step 3: Receive client input (game phase only) ────────────────────
        if (clientPhase == CP_PLAYING) {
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
                clientPhase = CP_NONE;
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

        if (ball.y + ball.radius > SCREEN_H || ball.y - ball.radius < 0) {
            ball.speedY = -ball.speedY;
            colorIndex++;
        }

        leftRec  = { left.x,  left.y,  left.width,  left.height  };
        rightRec = { right.x, right.y, right.width, right.height };

        if (CheckCollisionCircleRec({ ball.x, ball.y }, ball.radius, leftRec)  ||
            CheckCollisionCircleRec({ ball.x, ball.y }, ball.radius, rightRec)) {
            ball.speedX = -ball.speedX;
            colorIndex++;
        }

        if (ball.x < 0) {
            rightScore++;
            colorIndex++;
            ball.x = SCREEN_W/2; ball.y = SCREEN_H/2; ball.speedX =  300;
        }
        if (ball.x > SCREEN_W) {
            leftScore++;
            colorIndex++;
            ball.x = SCREEN_W/2; ball.y = SCREEN_H/2; ball.speedX = -300;
        }

        // ── Send game state to authenticated client ───────────────────────────
        if (clientPhase == CP_PLAYING) {
            GameState gs{ ball.x, ball.y, left.y, right.y, leftScore, rightScore, colorIndex };
            if (!sendAll(clientSock, &gs, sizeof(gs))) {
                closesocket(clientSock);
                clientSock  = INVALID_SOCKET;
                clientPhase = CP_NONE;
                clientInput = {};
                SetWindowTitle("Pong - Server  [W/S = your paddle]  Waiting for client...");
            }
        }

        // ── Draw ──────────────────────────────────────────────────────────────
        {
            Color col = getPongColor(colorIndex);
            BeginDrawing();
            ClearBackground(BLACK);
            DrawLine(SCREEN_W/2, 0, SCREEN_W/2, SCREEN_H, GRAY);
            DrawCircle((int)ball.x, (int)ball.y, ball.radius, col);
            DrawRectangleRec(leftRec,  col);
            DrawRectangleRec(rightRec, col);
            DrawText(TextFormat("%i", leftScore),  SCREEN_W/4,   20, 40, col);
            DrawText(TextFormat("%i", rightScore), 3*SCREEN_W/4, 20, 40, col);
            if (clientPhase == CP_NONE)
                DrawText("Waiting for client...", SCREEN_W/2 - 140, SCREEN_H/2 - 10, 20, YELLOW);
            else if (clientPhase == CP_AUTH)
                DrawText("Authenticating...", SCREEN_W/2 - 110, SCREEN_H/2 - 10, 20, YELLOW);
            EndDrawing();
        }
    }

    if (clientSock != INVALID_SOCKET) closesocket(clientSock);
    closesocket(listenSock);
    WSACleanup();
    CloseWindow();
    return 0;
}

// ── Client ─────────────────────────────────────────────────────────────────────

int runClient(const char* serverIP, const char* username, const char* password) {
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
    // NOTE: socket is still blocking here — auth handshake uses recvAll/sendAll.
    setNoDelay(sock);

    // ── Step 1: Send credentials ──────────────────────────────────────────────
    AuthRequest req{};
    strncpy(req.username, username, 31);
    strncpy(req.password, password, 31);

    if (!sendAll(sock, &req, sizeof(req))) {
        fprintf(stderr, "Failed to send auth request.\n");
        closesocket(sock); WSACleanup(); return 1;
    }

    // ── Step 2: Receive auth response ─────────────────────────────────────────
    AuthResponse resp{};
    if (!recvAll(sock, &resp, sizeof(resp))) {
        fprintf(stderr, "Failed to receive auth response.\n");
        closesocket(sock); WSACleanup(); return 1;
    }

    if (!resp.accepted) {
        fprintf(stderr, "Authentication rejected for user '%s'.\n", username);
        closesocket(sock); WSACleanup(); return 1;
    }

    // Auth accepted — store token and switch socket to non-blocking for game loop
    char token[17];
    memcpy(token, resp.token, 16);
    token[16] = '\0';
    fprintf(stdout, "Authenticated. Session token: %s\n", token);

    setNonBlocking(sock);

    // ── Step 3: Enter game loop ───────────────────────────────────────────────
    GameState state{ SCREEN_W/2.0f, SCREEN_H/2.0f,
                     SCREEN_H/2.0f - 50.0f, SCREEN_H/2.0f - 50.0f, 0, 0, 0 };

    char stateBuf[sizeof(GameState)];
    int  stateOffset = 0;

    char titleBuf[128];
    snprintf(titleBuf, sizeof(titleBuf),
             "Pong - Client  [UP/DOWN]  User: %.31s  Token: %.16s", username, token);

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
        Rectangle leftRec  = { 50.0f,                    state.leftPaddleY,  20.0f, 100.0f };
        Rectangle rightRec = { SCREEN_W - 50.0f - 20.0f, state.rightPaddleY, 20.0f, 100.0f };

        {
            Color col = getPongColor(state.colorIndex);
            BeginDrawing();
            ClearBackground(BLACK);
            DrawLine(SCREEN_W/2, 0, SCREEN_W/2, SCREEN_H, GRAY);
            DrawCircle((int)state.ballX, (int)state.ballY, 10, col);
            DrawRectangleRec(leftRec,  col);
            DrawRectangleRec(rightRec, col);
            DrawText(TextFormat("%i", state.leftScore),  SCREEN_W/4,   20, 40, col);
            DrawText(TextFormat("%i", state.rightScore), 3*SCREEN_W/4, 20, 40, col);
            EndDrawing();
        }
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
    //   pong.exe                              → server mode  (left paddle: W / S)
    //   pong.exe <server_ip> <user> <pass>    → client mode  (right paddle: UP / DOWN)
    if (argc >= 4)
        return runClient(argv[1], argv[2], argv[3]);
    if (argc >= 2) {
        fprintf(stderr, "Usage: pong.exe <server_ip> <username> <password>\n");
        return 1;
    }
    return runServer();
}

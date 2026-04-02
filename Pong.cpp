#include "raylib.h"
#include <cmath>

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

int main() {
    // Initialization
    const int screenWidth = 800;
    const int screenHeight = 600;
    
    InitWindow(screenWidth, screenHeight, "Pong Game");
    SetTargetFPS(60);

    // Ball setup
    Ball ball;
    ball.x = screenWidth/2;
    ball.y = screenHeight/2;
    ball.radius = 10;
    ball.speedX = 300;
    ball.speedY = 300;

    // Paddle setup
    Paddle leftPaddle;
    leftPaddle.x = 50;
    leftPaddle.y = screenHeight/2 - 50;
    leftPaddle.width = 20;
    leftPaddle.height = 100;
    leftPaddle.speed = 400;

    Paddle rightPaddle;
    rightPaddle.x = screenWidth - 50 - 20;
    rightPaddle.y = screenHeight/2 - 50;
    rightPaddle.width = 20;
    rightPaddle.height = 100;
    rightPaddle.speed = 400;

    // Score
    int leftScore = 0;
    int rightScore = 0;

    // Game loop
    while (!WindowShouldClose()) {
        // Update
        float deltaTime = GetFrameTime();

        // Ball movement
        ball.x += ball.speedX * deltaTime;
        ball.y += ball.speedY * deltaTime;

        // Left paddle movement
        if (IsKeyDown(KEY_W) && leftPaddle.y > 0)
            leftPaddle.y -= leftPaddle.speed * deltaTime;
        if (IsKeyDown(KEY_S) && leftPaddle.y < screenHeight - leftPaddle.height)
            leftPaddle.y += leftPaddle.speed * deltaTime;

        // Right paddle movement
        if (IsKeyDown(KEY_UP) && rightPaddle.y > 0)
            rightPaddle.y -= rightPaddle.speed * deltaTime;
        if (IsKeyDown(KEY_DOWN) && rightPaddle.y < screenHeight - rightPaddle.height)
            rightPaddle.y += rightPaddle.speed * deltaTime;

        // Ball collision with top and bottom
        if (ball.y + ball.radius > screenHeight || ball.y - ball.radius < 0) {
            ball.speedY = -ball.speedY;
        }

        // Ball collision with paddles
        Rectangle leftPaddleRec = {leftPaddle.x, leftPaddle.y, leftPaddle.width, leftPaddle.height};
        Rectangle rightPaddleRec = {rightPaddle.x, rightPaddle.y, rightPaddle.width, rightPaddle.height};
        
        float ballSpeed = sqrtf(ball.speedX * ball.speedX + ball.speedY * ball.speedY);

        if (CheckCollisionCircleRec({ball.x, ball.y}, ball.radius, leftPaddleRec)) {
            float hitPos = (ball.y - (leftPaddle.y + leftPaddle.height / 2)) / (leftPaddle.height / 2);
            float angle = hitPos * 60.0f * DEG2RAD;
            ball.speedX =  ballSpeed * cosf(angle);
            ball.speedY =  ballSpeed * sinf(angle);
        }

        if (CheckCollisionCircleRec({ball.x, ball.y}, ball.radius, rightPaddleRec)) {
            float hitPos = (ball.y - (rightPaddle.y + rightPaddle.height / 2)) / (rightPaddle.height / 2);
            float angle = hitPos * 60.0f * DEG2RAD;
            ball.speedX = -ballSpeed * cosf(angle);
            ball.speedY =  ballSpeed * sinf(angle);
        }

        // Scoring
        if (ball.x < 0) {
            rightScore++;
            ball.x = screenWidth/2;
            ball.y = screenHeight/2;
            ball.speedX = 300;
        }
        if (ball.x > screenWidth) {
            leftScore++;
            ball.x = screenWidth/2;
            ball.y = screenHeight/2;
            ball.speedX = -300;
        }

        // Draw
        BeginDrawing();
        ClearBackground(BLACK);

        // Draw center line
        DrawLine(screenWidth/2, 0, screenWidth/2, screenHeight, GRAY);

        // Draw ball
        DrawCircle(ball.x, ball.y, ball.radius, WHITE);

        // Draw paddles
        DrawRectangleRec(leftPaddleRec, WHITE);
        DrawRectangleRec(rightPaddleRec, WHITE);

        // Draw scores
        DrawText(TextFormat("%i", leftScore), screenWidth/4, 20, 40, WHITE);
        DrawText(TextFormat("%i", rightScore), 3*screenWidth/4, 20, 40, WHITE);

        EndDrawing();
    }

    CloseWindow();
    return 0;
}

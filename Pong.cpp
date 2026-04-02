#include "raylib.h"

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
    leftPaddle.height = 100;         // Start Value
    leftPaddle.speed = 400;

    Paddle rightPaddle;
    rightPaddle.x = screenWidth - 50 - 20;
    rightPaddle.y = screenHeight/2 - 50;
    rightPaddle.width = 20;
    rightPaddle.height = 100;       // Start Value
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

        // Computation: Left paddle movement
        if (IsKeyDown(KEY_W) && leftPaddle.y > 0)           // IsKeyDown(KEY_W) .. Keyboard Input function
            leftPaddle.y -= leftPaddle.speed * deltaTime;   // Bewegungsgleichung
        if (IsKeyDown(KEY_S) && leftPaddle.y < screenHeight - leftPaddle.height)
            leftPaddle.y += leftPaddle.speed * deltaTime;

        // Computation: Right paddle movement
        if (IsKeyDown(KEY_UP)   && rightPaddle.y > 0)
            rightPaddle.y -= rightPaddle.speed * deltaTime;
        if (IsKeyDown(KEY_DOWN) && rightPaddle.y < screenHeight - rightPaddle.height) // Maximal an der Decke
            rightPaddle.y += rightPaddle.speed * deltaTime;
            // screenHeight > 0 .. Über den rand, dann keine Bewegunsgleichung Pos. aktualisieren

        // Ball collision with top and bottom
        if (ball.y + ball.radius > screenHeight || ball.y - ball.radius < 0) { 
            /*
          Order of operations (precedence, high to low):

            - 1. + and - are evaluated first → produces ball.y + ball.radius and ball.y - ball.radius
            - 2. > and < are evaluated next → produces two booleans
            - 3. || is evaluated last → combines the two booleans

        */ 
            //   So it reads as: (ball.y + ball.radius > screenHeight) || (ball.y - ball.radius < 0)
            ball.speedY = - ball.speedY;    // Direction Change upon the Top/Bottom border
        }

        // Ball collision with paddles // from the GL Package
        Rectangle leftPaddleRec = {leftPaddle.x, leftPaddle.y, leftPaddle.width, leftPaddle.height};
        Rectangle rightPaddleRec = {rightPaddle.x, rightPaddle.y, rightPaddle.width, rightPaddle.height};
        
        // Check upon the raylib library
        if (CheckCollisionCircleRec({ball.x, ball.y}, ball.radius, leftPaddleRec) ||
            CheckCollisionCircleRec({ball.x, ball.y}, ball.radius, rightPaddleRec)) {
            ball.speedX = -ball.speedX;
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
        DrawRectangleRec(rightPaddleRec, WHITE); // Indem ich das Objekt manipuliere, erhalte ich motion.

        // Draw scores
        DrawText(TextFormat("%i", leftScore), screenWidth/4, 20, 40, WHITE);
        DrawText(TextFormat("%i", rightScore), 3*screenWidth/4, 20, 40, WHITE);

        EndDrawing();
    }

    CloseWindow();
    return 0;
}
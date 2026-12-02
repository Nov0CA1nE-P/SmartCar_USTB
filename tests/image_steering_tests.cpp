#include <cstdlib>
#include <cstring>
#include <iostream>
#include <opencv2/opencv.hpp>
#include "image.h"
#include "control.h"
#include "encoder_driver.h"
#include "camera_driver.h"
#include "motor_driver.h"
#include "servo_driver.h"

static unsigned int pulse = 0;
static int motor_left = 0, motor_right = 0;
static cv::Mat camera_frame;
int Camera_Init(void) { return 0; }
int Camera_ReadFrame(cv::Mat *frame) { *frame = camera_frame.clone(); return frame->empty() ? -1 : 0; }
void Camera_Release(void) {}
void Servo_SetPulse(unsigned int value) { pulse = value; }
void Encoder_Update(void) {}
int Encoder_DriverIsReady(void) { return 0; }
int Encoder_SetDirectionSigns(int, int) { return 0; }
EncoderDriverSnapshot Encoder_GetSnapshot(void)
{
    EncoderDriverSnapshot snapshot{};
    snapshot.left.raw.dir_raw = snapshot.right.raw.dir_raw = -1;
    return snapshot;
}
void Motor_Stop(void) { motor_left = motor_right = 0; }
void Motor_SetPwm(int left, int right) { motor_left = left; motor_right = right; }

static void require(bool condition, const char *message)
{
    if(!condition) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
static void clear_image()
{
    std::memset(g_VideoImageData, 0, sizeof(g_VideoImageData));
    binary_threshold = 130;
}
static void white(int row, int left, int right)
{
    for(int x = left; x <= right; ++x) g_VideoImageData[row][x] = 255;
}
static void straight(int left, int right)
{
    clear_image();
    for(int row = 0; row < MAX_VIDEO_LINE; ++row) white(row, left, right);
    Search(); calcTurningCenter();
    Control_SetTurningCenter(Image_GetTurningCenter());
    Control_Update5ms();
}

int main()
{
    Control_Init(); Control_SetServoPid(2, 0, 0);
    straight(50, 110);
    require(turning_center == 80 && pulse == 1600, "centered lane gives neutral steering");
    straight(30, 90);
    require(turning_center == 60 && pulse == 1640, "left image offset gives proportional PWM");
    straight(70, 130);
    require(turning_center == 100 && pulse == 1560, "right image offset gives opposite PWM");
    require(!Control_IsRunning() && motor_left == 0 && motor_right == 0,
            "steering updates while motors remain stopped");

    // Physical observation on this car: the old left+/right- mapping reverses.
    // Exercise the real command handler, control loop, steering and STOP together.
    ProtocolCommand motor_command = {};
    std::strcpy(motor_command.type, "MOTOR_BASE");
    motor_command.param_count = 1;
    std::strcpy(motor_command.params[0], "800");
    require(Control_HandleCommand(&motor_command) == 1, "motor base command accepted");
    Control_SetRunState(1);
    straight(50, 110);
    require(motor_left == -800 && motor_right == 800 && pulse == 1600,
            "positive base maps to this car's forward channel polarities");
    straight(70, 130);
    require(motor_left < 0 && motor_right > 0 && -motor_left > motor_right && pulse == 1560,
            "right turn preserves steering and makes left motor magnitude larger");
    straight(30, 90);
    require(motor_left < 0 && motor_right > 0 && motor_right > -motor_left && pulse == 1640,
            "left turn preserves steering and makes right motor magnitude larger");
    std::strcpy(motor_command.params[0], "0");
    Control_HandleCommand(&motor_command);
    Control_Update5ms();
    require(motor_left == 0 && motor_right == 0, "zero base stays zero when running");
    std::strcpy(motor_command.params[0], "800");
    Control_HandleCommand(&motor_command);
    Control_SetRunState(0);
    Control_Update5ms();
    require(motor_left == 0 && motor_right == 0 && pulse == 1640,
            "STOP neutralizes both motors and preserves steering");

    Control_UpdateStartButton(1, 0); Control_UpdateStartButton(1, 30);
    Control_UpdateStartButton(0, 40);
    require(Control_UpdateStartButton(0, 70) == StartButtonEvent::Queued,
            "physical key request is wired into production control");
    Control_UpdateStartButton(0, 2069); Control_Update5ms();
    require(motor_left == 0 && motor_right == 0, "motors stay neutral throughout key countdown");
    Control_SetRunState(0);
    Control_UpdateStartButton(0, 2070); Control_Update5ms();
    require(!Control_IsRunning() && motor_left == 0 && motor_right == 0,
            "web STOP cancels production key start at deadline");
    Control_UpdateStartButton(1, 3000); Control_UpdateStartButton(1, 3030);
    Control_UpdateStartButton(0, 3040); Control_UpdateStartButton(0, 3070);
    require(Control_UpdateStartButton(0, 5070) == StartButtonEvent::Started,
            "fresh physical key press starts production control after delay");
    Control_Update5ms();
    require(Control_IsRunning() && motor_left < 0 && motor_right > 0 && pulse == 1640,
            "key start preserves corrected motor direction and existing steering");
    Control_SetRunState(0); Control_Update5ms();
    require(motor_left == 0 && motor_right == 0, "web STOP stops a key-started car");

    clear_image(); white(0, 20, 140);
    for(int row = 1; row < MAX_VIDEO_LINE; ++row) { white(row, 20, 30); white(row, 70, 140); }
    Search(); calcTurningCenter();
    require(edge_l[1].y == 70 && turning_center > 100, "split lane follows nearest center, not leftmost blob");

    clear_image(); white(0, 0, 120); white(1, 20, 40); white(1, 70, 110);
    Search();
    require(edge_l[1].y == 70, "equal distance uses wider connected block");

    straight(70, 130); clear_image(); Search(); calcTurningCenter();
    Control_SetTurningCenter(turning_center); Control_Update5ms();
    require(mid_point_num == 0 && turning_center == 80 && pulse == 1600,
            "no line clears previous turn instead of keeping stale center");

    clear_image(); white(0, 50, 110); white(1, 0, 10); Search();
    require(mid_point_num == 1, "disconnected blob does not replace connected lane");
    clear_image();
    for(int row = 0; row < MAX_VIDEO_LINE; ++row)
        white(row, row <= TURNING_CALC_HEIGHT ? 50 : 70, row <= TURNING_CALC_HEIGHT ? 110 : 130);
    Search(); calcTurningCenter();
    require(turning_center == 80, "rows beyond lookahead do not steer");

    Control_SetTurningCenter(-100); Control_Update5ms();
    require(pulse == SERVO_MAX_VALUE, "upper mechanical PWM bound retained");
    Control_SetTurningCenter(300); Control_Update5ms();
    require(pulse == SERVO_MIN_VALUE, "lower mechanical PWM bound retained");

    camera_frame = cv::Mat::zeros(CAMERA_FRAME_HEIGHT, CAMERA_FRAME_WIDTH, CV_8UC3);
    cv::rectangle(camera_frame, cv::Point(49, 0), cv::Point(109, 119), cv::Scalar(255,255,255), -1);
    require(Image_Init() == 0 && Image_Update() == 0, "production capture ROI flip and Otsu pipeline");
    require(turning_center == 80 && mid_point_num == 97, "camera pipeline extracts centered lane");
    Image_DrawOverlay();
    const auto *overlay = Image_GetOverlayFrame();
    require(overlay->cols == 160 && overlay->rows == 123 && overlay->channels() == 3,
            "color overlay and diagnostic footer render");
    require(overlay->at<cv::Vec3b>(80, 50)[2] > 200, "left edge is red");
    require(overlay->at<cv::Vec3b>(80, 110)[1] > 200, "right edge is green");
    require(overlay->at<cv::Vec3b>(82, 80)[0] > 200, "midline is blue between reference dashes");
    cv::imwrite("synthetic-overlay.png", *overlay);
    camera_frame.setTo(cv::Scalar(0,0,0));
    require(Image_Update() == 0 && mid_point_num == 0 && turning_center == 80,
            "blank camera image clears turn");
    Image_Release();
    std::cout << "PASS: production image pipeline, split selection, lookahead, lost-line reset, "
                 "proportional steering, motor direction, differential, STOP, PWM limits and overlay colors\n";
}

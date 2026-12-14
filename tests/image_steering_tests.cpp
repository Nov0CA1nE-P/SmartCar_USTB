#include <cmath>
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
void Encoder_UpdateDt(float) {}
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

    // Reset corridor hysteresis via a blank frame before testing 2-frame entry confirmation
    clear_image(); Search(); calcTurningCenter();

    // Wave 5: synthetic smooth mild S-wave confirms on frame 1 and activates straight_corridor on frame 2
    clear_image();
    for(int row = 0; row < MAX_VIDEO_LINE; ++row) {
        const int shift = static_cast<int>(std::lround(10.0 * std::sin(row * 0.16)));
        white(row, 48 + shift, 112 + shift);
    }
    Search(); calcTurningCenter();
    const auto s_diag1 = Image_GetPathDiagnostics();
    require(!s_diag1.straight_corridor && s_diag1.corridor_reject == CorridorReject::Confirming,
            "first feasible S-wave frame waits for 2-frame confirmation");
    Search(); calcTurningCenter();
    const auto s_diag = Image_GetPathDiagnostics();
    require(s_diag.straight_corridor && std::abs(turning_center - IMAGE_CENTER_X) <= 6 && s_diag.far_curve_error == 0.0f &&
            s_diag.corridor_state == CorridorState::Fresh && s_diag.corridor_reject == CorridorReject::Ok &&
            s_diag.corridor_target_col >= 0.0f,
            "mild S-wave triggers straight corridor straightening on frame 2 without false far-curve slowdown");

    // Wave 5: continuous moving S-wave WITH single-side edge clipping (real lab scenario!) stays active & steady
    double min_sw_out = 1e9, max_sw_out = -1e9;
    int sw_active_frames = 0;
    for(int step = 0; step < 10; ++step) {
        clear_image();
        const double phase = step * 0.45;
        for(int row = 0; row < MAX_VIDEO_LINE; ++row) {
            const double half_w = std::max(18.0, 56.0 - 0.42 * row);
            const double center_r = 80.0 + 14.0 * std::sin(row * 0.14 - phase) + (step % 2 == 0 ? 18.0 : -18.0) * std::max(0.0, 1.0 - row / 45.0);
            const int l = std::max(0, static_cast<int>(std::lround(center_r - half_w)));
            const int r = std::min(MAX_VIDEO_POINT - 1, static_cast<int>(std::lround(center_r + half_w)));
            white(row, l, r);
        }
        Search(); calcTurningCenter();
        const auto d = Image_GetPathDiagnostics();
        if(d.straight_corridor) {
            ++sw_active_frames;
            min_sw_out = std::min(min_sw_out, static_cast<double>(d.corridor_out_center));
            max_sw_out = std::max(max_sw_out, static_cast<double>(d.corridor_out_center));
        }
    }
    require(sw_active_frames >= 8 && (max_sw_out - min_sw_out) <= 18.0,
            "moving S-wave with single-side edge clipping stays active with tightly stabilized target");

    // Wave 5: active corridor -> sudden sharp far RIGHT bend exits on frame 1 and restores far_curve_error
    clear_image();
    for(int row = 0; row < MAX_VIDEO_LINE; ++row) {
        const int shift = row < 48 ? 0 : std::min(55, (row - 48) * 2);
        white(row, std::min(155, 50 + shift), std::min(159, 110 + shift));
    }
    Search(); calcTurningCenter();
    const auto bend_diag = Image_GetPathDiagnostics();
    require(!bend_diag.straight_corridor && bend_diag.far_curve_error > 26.0f &&
            bend_diag.corridor_state == CorridorState::Off && bend_diag.corridor_reject != CorridorReject::Ok,
            "sharp far right bend immediately exits corridor on frame 1 and raises far_curve_error");

    // Wave 5: re-enter corridor on oblique S-wave, then test sudden sharp LEFT bend immediate exit
    for(int f = 0; f < 2; ++f) {
        clear_image();
        for(int row = 0; row < MAX_VIDEO_LINE; ++row) {
            const double yaw_shift = 0.20 * (row - 40);
            const double s_shift = 7.0 * std::sin(row * 0.16);
            const int l = static_cast<int>(std::lround(46.0 + yaw_shift + s_shift));
            const int r = static_cast<int>(std::lround(114.0 + yaw_shift + s_shift));
            white(row, std::max(0, l), std::min(159, r));
        }
        Search(); calcTurningCenter();
    }
    const auto oblique_diag = Image_GetPathDiagnostics();
    require(oblique_diag.straight_corridor && oblique_diag.far_curve_error == 0.0f,
            "oblique S-wave triggers feasible straight corridor on frame 2");
    clear_image();
    for(int row = 0; row < MAX_VIDEO_LINE; ++row) {
        const int shift = row < 48 ? 0 : std::min(55, (row - 48) * 2);
        white(row, std::max(0, 50 - shift), std::max(4, 110 - shift));
    }
    Search(); calcTurningCenter();
    const auto lbend_diag = Image_GetPathDiagnostics();
    require(!lbend_diag.straight_corridor && lbend_diag.far_curve_error > 26.0f,
            "sharp far left bend immediately exits corridor on frame 1 and raises far_curve_error");

    straight(70, 130); clear_image(); Search(); calcTurningCenter();
    Control_SetTurningCenter(turning_center); Control_Update5ms();
    require(mid_point_num == 0 && turning_center == 80 && pulse == 1600,
            "gentle offset no line clears previous turn instead of keeping stale center");

    straight(110, 159);
    const int sharp_center = turning_center;
    require(sharp_center >= 105, "sharp right lane gives large positive center");
    clear_image();
    for(int f = 1; f <= 15; ++f) {
        Search(); calcTurningCenter();
        require(turning_center == sharp_center, "sharp turn holds steering across brief lost-line frames");
    }
    Search(); calcTurningCenter();
    require(turning_center == 80, "prolonged lost line returns to center after 15 frames");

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

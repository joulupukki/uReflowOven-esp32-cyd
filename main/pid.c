#include "pid.h"

#include <string.h>

void pid_init(pid_ctrl_t *pid, double kp, double ki, double kd) {
    memset(pid, 0, sizeof(*pid));
    pid->kp = pid->kp_backup = kp;
    pid->ki = pid->ki_backup = ki;
    pid->kd = pid->kd_backup = kd;
    pid->first_run = true;
}

double pid_update(pid_ctrl_t *pid, double temp, double setpoint) {
    double error = setpoint - temp;
    if (pid->first_run) {
        pid->last_error = error;
        pid->first_run = false;
    }
    double p = pid->kp * error;
    double d = pid->kd * (error - pid->last_error);
    pid->last_error = error;
    if (pid->ki_is_enabled) {
        pid->integration += error;
    }
    double i = pid->integration * pid->ki;
    pid->last_output = p + i + d;
    return pid->last_output;
}

void pid_ki_enable(pid_ctrl_t *pid, bool enable) {
    pid->ki_is_enabled = enable;
}

void pid_reset(pid_ctrl_t *pid, double kp, double ki, double kd) {
    if (kp != 0.0 || ki != 0.0 || kd != 0.0) {
        pid->kp = kp;
        pid->ki = ki;
        pid->kd = kd;
    } else {
        pid->kp = pid->kp_backup;
        pid->ki = pid->ki_backup;
        pid->kd = pid->kd_backup;
    }
    pid->integration = 0;
    pid->last_error = 0;
    pid->first_run = true;
}

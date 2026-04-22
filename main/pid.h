#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double kp, ki, kd;
    double kp_backup, ki_backup, kd_backup;
    double last_error;
    double integration;
    double last_output;
    bool ki_is_enabled;
    bool first_run;
} pid_ctrl_t;

void pid_init(pid_ctrl_t *pid, double kp, double ki, double kd);
double pid_update(pid_ctrl_t *pid, double temp, double setpoint);
void pid_ki_enable(pid_ctrl_t *pid, bool enable);
void pid_reset(pid_ctrl_t *pid, double kp, double ki, double kd);

#ifdef __cplusplus
}
#endif

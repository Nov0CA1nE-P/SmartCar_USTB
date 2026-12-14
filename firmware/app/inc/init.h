#ifndef APP_INIT_H
#define APP_INIT_H

#include <atomic>
#include "vehicle_comm.h"

int systemInit(VehicleComm_CommandCallback command_callback,
               const std::atomic<bool> *program_running,
               bool enable_comm = true);

#endif /* APP_INIT_H */

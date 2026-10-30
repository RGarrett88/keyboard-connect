#pragma once
void bluetooth_init();
void bluetooth_task();
void bluetooth_command(const char *command);
bool bluetooth_ready();

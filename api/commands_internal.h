/* The command functions, implemented in cmd_*.c and listed in commands.c. */
#ifndef CLACK_API_COMMANDS_INTERNAL_H
#define CLACK_API_COMMANDS_INTERNAL_H

#include "commands.h"

#define CMD(fn) bool fn(ClackSession *s, const cJSON *args, cJSON *result, ClackError *err)

/* cmd_career.c */
CMD(clack_cmd_career_advance);
CMD(clack_cmd_career_events);
CMD(clack_cmd_career_grant_submit);
CMD(clack_cmd_career_grants_list);
CMD(clack_cmd_career_job_answer);
CMD(clack_cmd_career_jobs_list);
CMD(clack_cmd_career_shop_buy);
CMD(clack_cmd_career_machine_build);
CMD(clack_cmd_career_machine_commission);
CMD(clack_cmd_career_machine_list);
CMD(clack_cmd_career_sheet_delete);
CMD(clack_cmd_career_sheet_list);
CMD(clack_cmd_career_sheet_read);
CMD(clack_cmd_career_sheet_write);
CMD(clack_cmd_career_shop_list);
CMD(clack_cmd_career_staff_fire);
CMD(clack_cmd_career_staff_hire);
CMD(clack_cmd_career_staff_list);
CMD(clack_cmd_career_start);
CMD(clack_cmd_career_status);

/* cmd_chip.c */
CMD(clack_cmd_chip_delete);
CMD(clack_cmd_chip_list);
CMD(clack_cmd_chip_new);
CMD(clack_cmd_chip_read);
CMD(clack_cmd_chip_rename);
CMD(clack_cmd_chip_write);
CMD(clack_cmd_edit_connect);
CMD(clack_cmd_edit_part_delete);
CMD(clack_cmd_edit_part_move);
CMD(clack_cmd_edit_part_place);
CMD(clack_cmd_edit_wire_delete);
CMD(clack_cmd_edit_part_rename);
CMD(clack_cmd_edit_wire_draw);
CMD(clack_cmd_edit_wire_erase);
CMD(clack_cmd_inspect_parts);
CMD(clack_cmd_test_delete);
CMD(clack_cmd_test_list);
CMD(clack_cmd_test_read);
CMD(clack_cmd_test_run);
CMD(clack_cmd_test_write);

/* cmd_project.c */
CMD(clack_cmd_project_info);
CMD(clack_cmd_project_new);
CMD(clack_cmd_project_open);
CMD(clack_cmd_project_save);
CMD(clack_cmd_project_settings_get);
CMD(clack_cmd_project_settings_set);

/* cmd_sim.c */
CMD(clack_cmd_devices_button_press);
CMD(clack_cmd_devices_switch_set);
CMD(clack_cmd_devices_view);
CMD(clack_cmd_inspect_diagnostics);
CMD(clack_cmd_inspect_nets);
CMD(clack_cmd_power_cycle);
CMD(clack_cmd_power_off);
CMD(clack_cmd_power_on);
CMD(clack_cmd_probe_pins_set);
CMD(clack_cmd_probe_read);
CMD(clack_cmd_sim_close);
CMD(clack_cmd_sim_open);
CMD(clack_cmd_sim_run);
CMD(clack_cmd_sim_status);
CMD(clack_cmd_sim_step);

#endif

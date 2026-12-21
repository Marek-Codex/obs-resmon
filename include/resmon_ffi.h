#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void resmon_free_string(char *ptr);
void resmon_init(const char *config_path_utf8);
void resmon_shutdown(void);
char *resmon_get_config_json(void);
char *resmon_save_config_json(const char *config_json_utf8);
char *resmon_push_snapshot_json(const char *snapshot_json_utf8);
char *resmon_get_view_json(void);
void resmon_reset_history(void);
char *resmon_copy_report_text(void);
char *resmon_get_ui_icon_ops_json(const char *name_utf8);

#ifdef __cplusplus
}
#endif

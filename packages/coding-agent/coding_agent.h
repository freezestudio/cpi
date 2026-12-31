#ifndef PI_CODING_AGENT_INTERNAL_H
#define PI_CODING_AGENT_INTERNAL_H

#include "agent/pi_agent.h"
#include "ai/pi_ai.h"
#include "base/json.h"
#include "base/pi_process.h"
#include "base/pi_util.h"
#include "codemode/pi_codemode.h"
#include "mcp/pi_mcp.h"
#include "telemetry/pi_telemetry.h"
#include "tui/pi_tui.h"

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

#define PI_APP_NAME "pi"
#define PI_VERSION "1.12.0"
#define PI_SESSION_VERSION 3

typedef struct pi_ca_session pi_ca_session_t;

typedef struct pi_ca_thinking_level {
    const char *name;
} pi_ca_thinking_level_t;

typedef struct pi_ca_tool_result {
    pi_json *content;
    pi_json *details;
    bool is_error;
} pi_ca_tool_result_t;

typedef int (*pi_ca_nested_tool_fn)(const char *name, const pi_json *args,
                                     pi_json **result_content, pi_json **result_details,
                                     bool *is_error, void *user_data);

typedef struct pi_ca_tool_context {
    const char *cwd;
    pi_json *codemode_store;
    const pi_json *all_tools;
    bool allow_shell;
    bool verbose;
    pi_ca_nested_tool_fn call_tool;
    void *tool_user_data;
} pi_ca_tool_context_t;

typedef int (*pi_ca_tool_run_fn)(const pi_json *args, pi_ca_tool_context_t *context,
                                 pi_ca_tool_result_t *result, char **error);

typedef struct pi_ca_tool_def {
    const char *name;
    const char *description;
    const char *snippet;
    const char *guidelines;
    const char *parameters_json;
    pi_ca_tool_run_fn run;
    bool builtin_extension;
    bool constrained_sampling;
} pi_ca_tool_def_t;

typedef struct pi_ca_tool_selection {
    bool read;
    bool write;
    bool edit;
    bool bash;
    bool powershell;
    bool grep;
    bool find;
    bool ls;
    bool codemode;
    bool tool_search;
} pi_ca_tool_selection_t;

typedef struct pi_ca_settings {
    bool loaded;
    bool project_trusted;
    pi_json *merged;
    pi_json *agents;
    pi_json *project;
    char *agent_dir;
    char *project_dir;
} pi_ca_settings_t;

typedef struct pi_ca_context_file {
    char *path;
    char *content;
} pi_ca_context_file_t;

typedef struct pi_ca_skill {
    char *name;
    char *description;
    char *file_path;
    char *base_dir;
    char *source;
    char *scope;
    char *source_base_dir;
    char *body;
    bool disable_model_invocation;
} pi_ca_skill_t;

typedef struct pi_ca_prompt_template {
    char *name;
    char *description;
    char *argument_hint;
    char *content;
    char *file_path;
    char *source;
    char *scope;
    char *source_base_dir;
} pi_ca_prompt_template_t;

typedef struct pi_ca_resources {
    pi_ca_context_file_t *context_files;
    size_t context_file_count;
    size_t context_file_cap;
    pi_ca_skill_t *skills;
    size_t skill_count;
    size_t skill_cap;
    pi_ca_prompt_template_t *templates;
    size_t template_count;
    size_t template_cap;
    pi_strlist_t extensions;
    pi_strlist_t themes;
    pi_strlist_t diagnostics;
    char *system_prompt_file_content;
    char *append_system_prompt;
} pi_ca_resources_t;

typedef struct pi_ca_model_catalog {
    pi_ai_model_list_t models;
    char *agent_dir;
    char *auth_path;
    char *models_path;
} pi_ca_model_catalog_t;

typedef struct pi_ca_session_options {
    bool no_session;
    const char *session_dir;
    const char *agent_dir;
    const char *session_path;
    const char *session_id;
    const char *name;
    const char *parent_session;
    const char *cwd;
} pi_ca_session_options_t;

void pi_ca_tool_result_init(pi_ca_tool_result_t *result);
void pi_ca_tool_result_free(pi_ca_tool_result_t *result);
void pi_ca_tool_result_set_text(pi_ca_tool_result_t *result, const char *text, bool is_error);
const pi_ca_tool_def_t *pi_ca_tools_all(size_t *count);
const pi_ca_tool_def_t *pi_ca_tools_find(const char *name);
int pi_ca_tools_execute(const char *name, const pi_json *args, pi_ca_tool_context_t *context,
                        pi_ca_tool_result_t *result, char **error);
pi_json *pi_ca_tools_definitions(const pi_ca_tool_selection_t *selection, size_t *out_count);
void pi_ca_tool_selection_default(pi_ca_tool_selection_t *selection);
int pi_ca_tool_selection_apply(pi_ca_tool_selection_t *selection, const char *list, bool replace, char **error);
int pi_ca_tool_selection_disable_all(pi_ca_tool_selection_t *selection);
int pi_ca_tool_selection_disable_builtin(pi_ca_tool_selection_t *selection);
int pi_ca_tool_selection_exclude(pi_ca_tool_selection_t *selection, const char *list);
bool pi_ca_tool_selection_enabled(const pi_ca_tool_selection_t *selection, const char *name);

pi_ca_session_t *pi_ca_session_new(const pi_ca_session_options_t *options);
pi_ca_session_t *pi_ca_session_load(const char *path, const char *cwd_override);
void pi_ca_session_free(pi_ca_session_t *session);
int pi_ca_session_save_header(pi_ca_session_t *session);
int pi_ca_session_append(pi_ca_session_t *session, pi_json *entry);
int pi_ca_session_append_message(pi_ca_session_t *session, pi_json *message);
int pi_ca_session_append_system_message(pi_ca_session_t *session, const char *content,
                                        const pi_json *sections, const pi_json *tools_added,
                                        const pi_json *tools_removed);
int pi_ca_session_append_model_change(pi_ca_session_t *session, const char *provider, const char *model_id);
int pi_ca_session_append_thinking_change(pi_ca_session_t *session, const char *level);
int pi_ca_session_append_session_info(pi_ca_session_t *session, const char *name);
int pi_ca_session_append_custom(pi_ca_session_t *session, const char *custom_type, const pi_json *data);
int pi_ca_session_append_label(pi_ca_session_t *session, const char *target_id, const char *label);
int pi_ca_session_append_compaction(pi_ca_session_t *session, const char *summary,
                                    const char *first_kept_id, long long tokens_before,
                                    const pi_json *usage, const pi_json *details,
                                    const pi_json *system_message);
int pi_ca_session_append_branch_summary(pi_ca_session_t *session, const char *from_id,
                                        const char *summary, const pi_json *usage, const pi_json *details);
int pi_ca_session_append_context_edit(pi_ca_session_t *session, const char *target_id,
                                      const pi_json *replacement);
const char *pi_ca_session_id(const pi_ca_session_t *session);
const char *pi_ca_session_path(const pi_ca_session_t *session);
const char *pi_ca_session_cwd(const pi_ca_session_t *session);
const char *pi_ca_session_leaf(const pi_ca_session_t *session);
const char *pi_ca_session_name(const pi_ca_session_t *session);
const pi_json *pi_ca_session_header(const pi_ca_session_t *session);
const pi_json *pi_ca_session_entries(const pi_ca_session_t *session);
size_t pi_ca_session_entry_count(const pi_ca_session_t *session);
pi_json *pi_ca_session_get_entry(const pi_ca_session_t *session, const char *id);
pi_json *pi_ca_session_active_path(const pi_ca_session_t *session);
pi_json *pi_ca_session_context_messages(const pi_ca_session_t *session);
pi_json *pi_ca_session_get_tree(const pi_ca_session_t *session);
pi_ca_session_t *pi_ca_session_fork(const pi_ca_session_t *session, const char *target_cwd,
                            const char *session_dir, const char *agent_dir,
                            const char *session_id, const char *name, char **error);
pi_ca_session_t *pi_ca_session_fork_at(const pi_ca_session_t *session, const char *leaf_id,
                                       const char *session_dir, const char *agent_dir, char **error);
int pi_ca_session_set_leaf(pi_ca_session_t *session, const char *leaf_id);
int pi_ca_session_append_model_info(pi_ca_session_t *session, const pi_json *assistant_message);

char *pi_ca_default_agent_dir(void);
char *pi_ca_default_session_dir(const char *cwd, const char *agent_dir);
char *pi_ca_session_file_name(const char *timestamp, const char *session_id);
char *pi_ca_session_dir_encoded(const char *cwd, const char *agent_dir);
char *pi_ca_session_continue_path(const char *cwd, const char *agent_dir, const char *session_dir);
char *pi_ca_session_find_path(const char *cwd, const char *agent_dir, const char *session_dir,
                              const char *id, char **error);
pi_json *pi_ca_session_list(const char *agent_dir, const char *session_dir, bool all_projects);
void pi_ca_collect_files(const char *root, pi_strlist_t *out, int limit);
int pi_ca_session_valid_id(const char *id);
char *pi_ca_session_new_id(void);
int pi_ca_session_export_html(const pi_ca_session_t *session, const char *output_path, char **error);

void pi_ca_settings_init(pi_ca_settings_t *settings, const char *cwd, const char *agent_dir,
                         const char *explicit_config, bool approve, bool no_approve);
void pi_ca_settings_free(pi_ca_settings_t *settings);
pi_json *pi_ca_settings_get(const pi_ca_settings_t *settings, const char *key);
const char *pi_ca_settings_string(const pi_ca_settings_t *settings, const char *key, const char *def);
bool pi_ca_settings_bool(const pi_ca_settings_t *settings, const char *key, bool def);
long long pi_ca_settings_int(const pi_ca_settings_t *settings, const char *key, long long def);
char *pi_ca_model_switch_thinking(const pi_ca_settings_t *settings, const char *provider,
                                  const char *model_id, const char *current);
int pi_ca_settings_write_agent(const char *agent_dir, pi_json *settings);
char *pi_ca_resolve_setting_value(const char *value, const char *base_dir);

void pi_ca_catalog_init(pi_ca_model_catalog_t *catalog, const char *agent_dir);
void pi_ca_catalog_free(pi_ca_model_catalog_t *catalog);
pi_ai_model_t *pi_ca_catalog_find(pi_ca_model_catalog_t *catalog, const char *pattern,
                                  const char *provider, const char *api_key,
                                  const char *base_url_override, char **error);
pi_ai_model_t *pi_ca_catalog_custom(pi_ca_model_catalog_t *catalog, const char *provider,
                                    const char *model_id, const char *api_key,
                                    const char *base_url);
char *pi_ca_catalog_api_key(const pi_ca_model_catalog_t *catalog, const char *provider,
                            const char *explicit_key);
bool pi_ca_catalog_has_provider(const pi_ca_model_catalog_t *catalog, const char *provider);
const char *pi_ca_provider_display_name(const char *provider);
pi_json *pi_ca_catalog_available_json(const pi_ca_model_catalog_t *catalog);
pi_json *pi_ca_catalog_available_json_for(const pi_ca_model_catalog_t *catalog, const char *explicit_key);

void pi_ca_resources_init(pi_ca_resources_t *resources);
void pi_ca_resources_free(pi_ca_resources_t *resources);
int pi_ca_resources_load(pi_ca_resources_t *resources, const char *cwd, const char *agent_dir,
                         const pi_ca_settings_t *settings, bool no_context_files,
                         bool no_skills, bool no_prompts, bool no_extensions,
                         const pi_strlist_t *extra_skills, const pi_strlist_t *extra_templates,
                         const pi_strlist_t *extra_extensions, const pi_strlist_t *extra_themes);
pi_json *pi_ca_build_system_sections(const pi_ca_resources_t *resources, const char *cwd,
                                     const char *custom_prompt, const char *append_prompt,
                                     const char *model_name, const char *model_provider,
                                     const char *model_id, const pi_ca_tool_selection_t *selection,
                                     const char *extra_instructions);
char *pi_ca_build_system_prompt(const pi_ca_resources_t *resources, const char *cwd,
                                const char *custom_prompt, const char *append_prompt,
                                const char *model_name, const char *model_provider,
                                const char *model_id, const pi_ca_tool_selection_t *selection,
                                const char *extra_instructions);
char *pi_ca_format_skills(const pi_ca_resources_t *resources);
char *pi_ca_expand_prompt_template(const pi_ca_resources_t *resources, const char *input, bool *expanded);

int pi_ca_mcp_load_servers(const char *agent_dir, const char *cwd, bool trust_project,
                           pi_json **servers, char **error);

typedef struct pi_ca_cli_options {
    bool print;
    bool print_json;
    char *mode;
    char *export_input;
    char *export_output;
    char *provider;
    char *model;
    char *api_key;
    char *thinking;
    char *models_scope;
    bool list_models;
    char *list_models_search;
    bool continue_session;
    bool resume_session;
    char *session_arg;
    char *session_id_arg;
    char *fork_arg;
    char *session_dir;
    char *agent_dir;
    char *name;
    bool no_session;
    char *tools_list;
    char *exclude_tools;
    bool no_tools;
    bool no_builtin_tools;
    char *system_prompt;
    pi_strlist_t append_system_prompts;
    char *tui_mode;
    char *theme;
    char *use_theme;
    bool interactive;
    bool no_themes;
    bool no_context_files;
    bool no_mcp;
    bool no_extensions;
    bool no_skills;
    bool no_prompt_templates;
    bool approve;
    bool no_approve;
    bool offline;
    bool verbose;
    bool debug;
    char *cwd;
    char *config_path;
    char *config_file_legacy;
    pi_strlist_t extensions;
    pi_strlist_t skills;
    pi_strlist_t prompt_templates;
    pi_strlist_t theme_paths;
    pi_strlist_t messages;
    pi_strlist_t file_args;
    bool legacy_tool_command;
    pi_strlist_t tool_args;
} pi_ca_cli_options_t;

typedef struct pi_ca_mcp_connection {
    char *name;
    pi_mcp_client_t *client;
    pi_json *tools;
    bool connected;
    char *exposure;
    pi_json *tool_exposure;
} pi_ca_mcp_connection_t;

typedef void (*pi_ca_runtime_event_hook_t)(const char *type, const pi_json *event, void *user_data);

typedef struct pi_ca_runtime {
    const pi_ca_cli_options_t *options;
    pi_ca_settings_t settings;
    pi_ca_model_catalog_t catalog;
    pi_ca_resources_t resources;
    pi_ca_session_t *session;
    pi_ai_model_t *model;
    pi_agent_t *agent;
    pi_ca_tool_selection_t selection;
    char *thinking_level;
    char *api_key;
    char *models_scope;
    char *cwd;
    char *agent_dir;
    char *session_dir;
    bool persist_session;
    bool json_events;
    bool rpc_events;
    bool auto_compaction;
    bool auto_retry;
    char *steering_mode;
    char *follow_up_mode;
    pi_json *codemode_store;
    pi_strlist_t loaded_tools;
    pi_ca_mcp_connection_t *mcp;
    size_t mcp_count;
    size_t mcp_cap;
    size_t model_cycle_index;
    bool prompt_active;
    bool abort_requested;
    char *last_error;
    pi_json *last_assistant;
    pi_telemetry_t *telemetry;
    bool suppress_events;
    pi_ca_runtime_event_hook_t ui_event_cb;
    void *ui_event_user;
    pthread_mutex_t output_mutex;
    pthread_mutex_t state_mutex;
    pthread_cond_t state_cond;
    bool rpc_worker_active;
    bool rpc_worker_done;
    bool rpc_worker_go;
    bool session_aborted;
} pi_ca_runtime_t;

void pi_ca_cli_options_init(pi_ca_cli_options_t *options);
void pi_ca_cli_options_free(pi_ca_cli_options_t *options);
void pi_ca_runtime_init_struct(pi_ca_runtime_t *runtime);
int pi_ca_runtime_init(pi_ca_runtime_t *runtime, const pi_ca_cli_options_t *options, char **error);
bool pi_ca_model_matches_scope_token(const pi_ai_model_t *model, const char *token);
size_t pi_ca_runtime_scoped_models(const pi_ca_runtime_t *runtime, const pi_ai_model_t ***out);
int pi_ca_runtime_rebind_cwd(pi_ca_runtime_t *runtime, const char *cwd, char **error);
void pi_ca_runtime_reload_session_state(pi_ca_runtime_t *runtime);
void pi_ca_runtime_free(pi_ca_runtime_t *runtime);
void pi_ca_runtime_emit(pi_ca_runtime_t *runtime, const char *type, pi_json *event);
int pi_ca_runtime_embed_messages(pi_ca_runtime_t *runtime, pi_json **messages_out);
int pi_ca_runtime_prompt(pi_ca_runtime_t *runtime, const pi_json *content,
                         pi_json **last_message, char **error);
int pi_ca_runtime_compact(pi_ca_runtime_t *runtime, const char *reason,
                          const char *custom_instructions, pi_json **result, char **error);
int pi_ca_runtime_rpc_loop(pi_ca_runtime_t *runtime);
int pi_ca_runtime_interactive(pi_ca_runtime_t *runtime);
char *pi_ca_runtime_last_text(const pi_ca_runtime_t *runtime);
int pi_ca_runtime_reload_agent(pi_ca_runtime_t *runtime);
long long pi_ca_runtime_context_tokens(pi_ca_runtime_t *runtime);
int pi_ca_run_subcommands(const pi_ca_cli_options_t *options, int argc, char **argv, int *handled);

#endif

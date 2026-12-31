#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "coding_agent.h"

#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>

void pi_ca_resources_init(pi_ca_resources_t *resources) {
    memset(resources, 0, sizeof(*resources));
    pi_strlist_init(&resources->extensions);
    pi_strlist_init(&resources->themes);
    pi_strlist_init(&resources->diagnostics);
}

void pi_ca_resources_free(pi_ca_resources_t *resources) {
    if (resources == NULL) return;
    for (size_t i = 0; i < resources->context_file_count; ++i) {
        free(resources->context_files[i].path);
        free(resources->context_files[i].content);
    }
    free(resources->context_files);
    for (size_t i = 0; i < resources->skill_count; ++i) {
        free(resources->skills[i].name);
        free(resources->skills[i].description);
        free(resources->skills[i].file_path);
        free(resources->skills[i].base_dir);
        free(resources->skills[i].source);
        free(resources->skills[i].scope);
        free(resources->skills[i].source_base_dir);
        free(resources->skills[i].body);
    }
    free(resources->skills);
    for (size_t i = 0; i < resources->template_count; ++i) {
        free(resources->templates[i].name);
        free(resources->templates[i].description);
        free(resources->templates[i].argument_hint);
        free(resources->templates[i].content);
        free(resources->templates[i].file_path);
        free(resources->templates[i].source);
        free(resources->templates[i].scope);
        free(resources->templates[i].source_base_dir);
    }
    free(resources->templates);
    pi_strlist_free(&resources->extensions);
    pi_strlist_free(&resources->themes);
    pi_strlist_free(&resources->diagnostics);
    free(resources->system_prompt_file_content);
    free(resources->append_system_prompt);
    memset(resources, 0, sizeof(*resources));
}

static char *unquote_yaml_scalar(const char *value) {
    size_t len = strlen(value);
    while (len > 0 && (value[len - 1] == ' ' || value[len - 1] == '\t' || value[len - 1] == '\r')) len--;
    if (len >= 2 && ((value[0] == '"' && value[len - 1] == '"') || (value[0] == '\'' && value[len - 1] == '\''))) {
        char quote = value[0];
        pi_buf_t buf;
        pi_buf_init(&buf);
        for (size_t i = 1; i + 1 < len; ++i) {
            char c = value[i];
            if (quote == '"' && c == '\\' && i + 2 < len) {
                char next = value[++i];
                if (next == 'n') pi_buf_append_char(&buf, '\n');
                else if (next == 't') pi_buf_append_char(&buf, '\t');
                else if (next == 'r') pi_buf_append_char(&buf, '\r');
                else pi_buf_append_char(&buf, next);
            } else if (quote == '\'' && c == '\'' && i + 2 < len && value[i + 1] == '\'') {
                pi_buf_append_char(&buf, '\'');
                i++;
            } else {
                pi_buf_append_char(&buf, c);
            }
        }
        return pi_buf_steal(&buf);
    }
    char *copy = pi_strndup(value, len);
    return copy;
}

static char *parse_frontmatter(const char *raw, pi_json **frontmatter_out) {
    pi_json *fm = pi_json_new_object();
    const char *body = raw;
    if (pi_str_startswith(raw, "---\n") || pi_str_startswith(raw, "---\r\n")) {
        const char *first_end = strchr(raw, '\n');
        const char *p = first_end + 1;
        const char *fm_end = NULL;
        const char *scan = p;
        while (*scan != '\0') {
            const char *line_end = strchr(scan, '\n');
            size_t line_len = line_end != NULL ? (size_t)(line_end - scan) : strlen(scan);
            if (line_len > 0 && scan[line_len - 1] == '\r') line_len--;
            if (line_len == 3 && strncmp(scan, "---", 3) == 0) { fm_end = scan; break; }
            if (line_end == NULL) break;
            scan = line_end + 1;
        }
        if (fm_end != NULL) {
            const char *after = fm_end;
            const char *line_end = strchr(after, '\n');
            if (line_end != NULL) after = line_end + 1;
            else after = after + 3;
            body = after;
            pi_strlist_t lines;
            pi_strlist_init(&lines);
            const char *cursor = p;
            while (cursor < fm_end) {
                const char *le = strchr(cursor, '\n');
                const char *limit = fm_end;
                if (le != NULL && le < limit) {
                    char *line = pi_strndup(cursor, (size_t)(le - cursor));
                    if (strlen(line) > 0 && line[strlen(line) - 1] == '\r') line[strlen(line) - 1] = '\0';
                    pi_strlist_push_owned(&lines, line);
                    cursor = le + 1;
                } else {
                    char *line = pi_strndup(cursor, (size_t)(fm_end - cursor));
                    if (strlen(line) > 0 && line[strlen(line) - 1] == '\r') line[strlen(line) - 1] = '\0';
                    pi_strlist_push_owned(&lines, line);
                    break;
                }
            }
            for (size_t i = 0; i < lines.count; ++i) {
                const char *line = lines.items[i];
                size_t indent = 0;
                while (line[indent] == ' ') indent++;
                if (line[indent] == '\0' || line[indent] == '#') continue;
                if (indent > 0) continue;
                const char *colon = strchr(line, ':');
                if (colon == NULL) continue;
                char *key = pi_strndup(line, (size_t)(colon - line));
                char *k = pi_str_trim(key);
                memmove(key, k, strlen(k) + 1);
                const char *value = colon + 1;
                while (*value == ' ' || *value == '\t') value++;
                size_t vlen = strlen(value);
                while (vlen > 0 && (value[vlen - 1] == ' ' || value[vlen - 1] == '\t' || value[vlen - 1] == '\r')) vlen--;
                char *vraw = pi_strndup(value, vlen);
                bool block = vlen > 0 && (vraw[0] == '|' || vraw[0] == '>');
                if (block) {
                    bool folded = vraw[0] == '>';
                    bool strip = strchr(vraw, '-') != NULL;
                    size_t j = i + 1;
                    pi_strlist_t block_lines;
                    pi_strlist_init(&block_lines);
                    size_t common_indent = (size_t)-1;
                    while (j < lines.count) {
                        const char *bl = lines.items[j];
                        size_t bi = 0;
                        while (bl[bi] == ' ') bi++;
                        if (bl[bi] == '\0') { pi_strlist_push(&block_lines, ""); j++; continue; }
                        if (bi == 0) break;
                        if (common_indent == (size_t)-1 || bi < common_indent) common_indent = bi;
                        pi_strlist_push(&block_lines, bl);
                        j++;
                    }
                    if (common_indent == (size_t)-1) common_indent = 0;
                    pi_buf_t out;
                    pi_buf_init(&out);
                    bool prev_text = false;
                    for (size_t b = 0; b < block_lines.count; ++b) {
                        const char *bl = block_lines.items[b];
                        size_t bi = 0;
                        while (bi < common_indent && bl[bi] == ' ') bi++;
                        const char *text = bl + bi;
                        if (folded) {
                            if (text[0] == '\0') {
                                pi_buf_append_char(&out, '\n');
                                prev_text = false;
                            } else {
                                if (prev_text) pi_buf_append_char(&out, ' ');
                                pi_buf_append(&out, text);
                                prev_text = true;
                            }
                        } else {
                            pi_buf_append(&out, text);
                            if (b + 1 < block_lines.count) pi_buf_append_char(&out, '\n');
                        }
                    }
                    if (!strip) {
                        if (out.len == 0 || out.data[out.len - 1] != '\n') pi_buf_append_char(&out, '\n');
                    } else {
                        while (out.len > 0 && out.data[out.len - 1] == '\n') out.len--;
                    }
                    pi_json_object_set_cstr(fm, key, pi_buf_cstr(&out));
                    pi_buf_free(&out);
                    pi_strlist_free(&block_lines);
                    i = j - 1;
                } else {
                    char *unquoted = unquote_yaml_scalar(vraw);
                    pi_json_object_set_cstr(fm, key, unquoted);
                    free(unquoted);
                }
                free(vraw);
                free(key);
            }
            pi_strlist_free(&lines);
        }
    }
    if (frontmatter_out != NULL) *frontmatter_out = fm;
    else pi_json_free(fm);
    return pi_strdup(body);
}

static void add_context_file(pi_ca_resources_t *resources, const char *path) {
    if (path == NULL || !pi_path_is_file(path)) return;
    for (size_t i = 0; i < resources->context_file_count; ++i) {
        if (strcmp(resources->context_files[i].path, path) == 0) return;
    }
    if (resources->context_file_count == resources->context_file_cap) {
        size_t cap = resources->context_file_cap == 0 ? 8 : resources->context_file_cap * 2;
        resources->context_files = pi_realloc(resources->context_files, cap * sizeof(pi_ca_context_file_t));
        resources->context_file_cap = cap;
    }
    pi_ca_context_file_t *file = &resources->context_files[resources->context_file_count++];
    file->path = pi_strdup(path);
    file->content = pi_read_file(path, NULL);
    if (file->content == NULL) file->content = pi_strdup("");
}

static void load_context_in_dir(pi_ca_resources_t *resources, const char *dir) {
    static const char *names[] = {"AGENTS.override.md", "AGENTS.md", "AGENTS.MD", "CLAUDE.md", "CLAUDE.MD", NULL};
    for (size_t i = 0; names[i] != NULL; ++i) {
        char *path = pi_path_join(dir, names[i]);
        if (pi_path_is_file(path)) {
            add_context_file(resources, path);
            free(path);
            break;
        }
        free(path);
    }
}

static void load_context_files(pi_ca_resources_t *resources, const char *cwd, const char *agent_dir) {
    load_context_in_dir(resources, agent_dir);
    pi_strlist_t dirs;
    pi_strlist_init(&dirs);
    char *current = pi_path_absolute(cwd);
    for (;;) {
        pi_strlist_push(&dirs, current);
        char *parent = pi_path_dirname(current);
        if (strcmp(parent, current) == 0) { free(parent); break; }
        free(current);
        current = parent;
    }
    for (size_t i = dirs.count; i > 0; --i) load_context_in_dir(resources, dirs.items[i - 1]);
    pi_strlist_free(&dirs);
    free(current);
}

static char *read_first_existing_file(const char *a, const char *b) {
    if (a != NULL && pi_path_is_file(a)) return pi_read_file(a, NULL);
    if (b != NULL && pi_path_is_file(b)) return pi_read_file(b, NULL);
    return NULL;
}

static void add_skill(pi_ca_resources_t *resources, const char *file_path, const char *base_dir,
                      const char *source, const char *scope, const char *source_base_dir) {
    char *raw = pi_read_file(file_path, NULL);
    if (raw == NULL) return;
    pi_json *fm = NULL;
    char *body = parse_frontmatter(raw, &fm);
    free(raw);
    const char *name = pi_json_value_string(fm, "name", NULL);
    const char *desc = pi_json_value_string(fm, "description", NULL);
    if (name == NULL || desc == NULL) {
        pi_strlist_push_owned(&resources->diagnostics, pi_asprintf("warning: skill %s missing name or description", file_path));
        pi_json_free(fm);
        free(body);
        return;
    }
    if (strlen(name) > 64 || strlen(desc) > 1024) {
        pi_strlist_push_owned(&resources->diagnostics, pi_asprintf("warning: skill %s exceeds name or description limit", file_path));
        pi_json_free(fm);
        free(body);
        return;
    }
    for (size_t i = 0; i < resources->skill_count; ++i) {
        if (strcmp(resources->skills[i].name, name) == 0) {
            pi_json_free(fm);
            free(body);
            return;
        }
    }
    if (resources->skill_count == resources->skill_cap) {
        size_t cap = resources->skill_cap == 0 ? 8 : resources->skill_cap * 2;
        resources->skills = pi_realloc(resources->skills, cap * sizeof(pi_ca_skill_t));
        resources->skill_cap = cap;
    }
    pi_ca_skill_t *skill = &resources->skills[resources->skill_count++];
    memset(skill, 0, sizeof(*skill));
    skill->name = pi_strdup(name);
    skill->description = pi_strdup(desc);
    skill->file_path = pi_strdup(file_path);
    skill->base_dir = pi_strdup(base_dir);
    skill->source = pi_strdup(source != NULL ? source : "local");
    skill->scope = pi_strdup(scope != NULL ? scope : "temporary");
    skill->source_base_dir = pi_strdup(source_base_dir != NULL ? source_base_dir : base_dir);
    skill->body = body;
    const char *disable_text = pi_json_value_string(fm, "disable-model-invocation", "false");
    bool disable = false;
    if (pi_parse_bool_setting(disable_text, &disable)) skill->disable_model_invocation = disable;
    pi_json_free(fm);
}

static void scan_skills_dir_meta(pi_ca_resources_t *resources, const char *dir,
                                 const char *source, const char *scope, const char *source_base_dir) {
    if (!pi_path_is_dir(dir)) return;
    char *skill_md = pi_path_join(dir, "SKILL.md");
    if (pi_path_is_file(skill_md)) {
        add_skill(resources, skill_md, dir, source, scope, source_base_dir);
        free(skill_md);
        return;
    }
    free(skill_md);
    DIR *dp = opendir(dir);
    if (dp == NULL) return;
    pi_strlist_t entries;
    pi_strlist_init(&entries);
    struct dirent *entry;
    while ((entry = readdir(dp)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        pi_strlist_push(&entries, entry->d_name);
    }
    closedir(dp);
    pi_strlist_sort(&entries);
    for (size_t i = 0; i < entries.count; ++i) {
        char *child = pi_path_join(dir, entries.items[i]);
        if (pi_path_is_dir(child)) {
            scan_skills_dir_meta(resources, child, source, scope, source_base_dir);
        } else if (pi_str_endswith(child, ".md")) {
            add_skill(resources, child, dir, source, scope, source_base_dir);
        }
        free(child);
    }
    pi_strlist_free(&entries);
}

static void add_template_file(pi_ca_resources_t *resources, const char *child,
                              const char *source, const char *scope, const char *source_base_dir) {
    char *raw = pi_read_file(child, NULL);
    if (raw == NULL) return;
    pi_json *fm = NULL;
    char *body = parse_frontmatter(raw, &fm);
    free(raw);
    char *base = pi_path_basename(child);
    size_t blen = strlen(base);
    if (blen > 3 && pi_str_endswith(base, ".md")) base[blen - 3] = '\0';
    const char *name = base;
    const char *description = pi_json_value_string(fm, "description", NULL);
    char *auto_description = NULL;
    if (description == NULL || description[0] == '\0') {
        description = "";
        const char *scan = body;
        while (*scan != '\0') {
            const char *line_end = strchr(scan, '\n');
            size_t line_len = line_end != NULL ? (size_t)(line_end - scan) : strlen(scan);
            while (line_len > 0 && (scan[line_len - 1] == '\r' || scan[line_len - 1] == ' ' || scan[line_len - 1] == '\t')) line_len--;
            size_t lead = 0;
            while (lead < line_len && (scan[lead] == ' ' || scan[lead] == '\t')) lead++;
            if (lead < line_len) {
                size_t take = line_len - lead > 60 ? 60 : line_len - lead;
                auto_description = pi_strndup(scan + lead, take);
                if (line_len - lead > 60) {
                    char *with = pi_asprintf("%s...", auto_description);
                    free(auto_description);
                    auto_description = with;
                }
                description = auto_description;
                break;
            }
            if (line_end == NULL) break;
            scan = line_end + 1;
        }
    }
    if (resources->template_count == resources->template_cap) {
        size_t cap = resources->template_cap == 0 ? 8 : resources->template_cap * 2;
        resources->templates = pi_realloc(resources->templates, cap * sizeof(pi_ca_prompt_template_t));
        resources->template_cap = cap;
    }
    pi_ca_prompt_template_t *tpl = &resources->templates[resources->template_count++];
    memset(tpl, 0, sizeof(*tpl));
    tpl->name = pi_strdup(name);
    tpl->description = pi_strdup(description);
    const char *hint = pi_json_value_string(fm, "argument-hint", NULL);
    tpl->argument_hint = hint != NULL ? pi_strdup(hint) : NULL;
    tpl->content = body;
    tpl->file_path = pi_strdup(child);
    tpl->source = pi_strdup(source != NULL ? source : "local");
    tpl->scope = pi_strdup(scope != NULL ? scope : "temporary");
    tpl->source_base_dir = pi_strdup(source_base_dir != NULL ? source_base_dir : "");
    pi_json_free(fm);
    free(auto_description);
    free(base);
}

static void scan_templates_dir_meta(pi_ca_resources_t *resources, const char *dir,
                                    const char *source, const char *scope, const char *source_base_dir) {
    if (!pi_path_is_dir(dir)) return;
    DIR *dp = opendir(dir);
    if (dp == NULL) return;
    pi_strlist_t entries;
    pi_strlist_init(&entries);
    struct dirent *entry;
    while ((entry = readdir(dp)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        pi_strlist_push(&entries, entry->d_name);
    }
    closedir(dp);
    pi_strlist_sort(&entries);
    for (size_t i = 0; i < entries.count; ++i) {
        char *child = pi_path_join(dir, entries.items[i]);
        if (pi_path_is_dir(child)) {
            scan_templates_dir_meta(resources, child, source, scope, source_base_dir);
        } else if (pi_str_endswith(child, ".md")) {
            add_template_file(resources, child, source, scope, source_base_dir);
        }
        free(child);
    }
    pi_strlist_free(&entries);
}


static void add_extension_path(pi_ca_resources_t *resources, const char *path) {
    if (path == NULL || path[0] == '\0') return;
    if (pi_str_startswith(path, "builtin:")) {
        if (!pi_strlist_contains(&resources->extensions, path)) pi_strlist_push(&resources->extensions, path);
        return;
    }
    char *resolved = pi_path_absolute(path);
    if (!pi_path_exists(resolved)) {
        pi_strlist_push_owned(&resources->diagnostics, pi_asprintf("warning: extension path not found: %s", path));
    } else if (!pi_strlist_contains(&resources->extensions, resolved)) {
        pi_strlist_push_owned(&resources->extensions, resolved);
        return;
    }
    free(resolved);
}

static void scan_resource_dir(pi_ca_resources_t *resources, const char *dir, bool is_extension) {
    if (is_extension) {
        if (pi_path_is_dir(dir)) {
            DIR *dp = opendir(dir);
            if (dp != NULL) {
                struct dirent *entry;
                while ((entry = readdir(dp)) != NULL) {
                    if (entry->d_name[0] == '.') continue;
                    char *child = pi_path_join(dir, entry->d_name);
                    add_extension_path(resources, child);
                    free(child);
                }
                closedir(dp);
            }
        } else if (pi_path_is_file(dir)) {
            add_extension_path(resources, dir);
        }
        return;
    }
    if (pi_path_is_dir(dir)) {
        DIR *dp = opendir(dir);
        if (dp == NULL) return;
        struct dirent *entry;
        while ((entry = readdir(dp)) != NULL) {
            if (entry->d_name[0] == '.') continue;
            char *child = pi_path_join(dir, entry->d_name);
            if (!pi_strlist_contains(&resources->themes, child)) pi_strlist_push_owned(&resources->themes, child);
            else free(child);
        }
        closedir(dp);
    }
}

static void load_setting_paths(pi_ca_resources_t *resources, const pi_json *settings, const char *key,
                               const char *base_dir, bool is_extension, const char *scope,
                               const char *source_base_dir) {
    if (settings == NULL) return;
    pi_json *array = pi_json_object_get(settings, key);
    if (array == NULL || array->type != PI_JSON_ARRAY) return;
    for (size_t i = 0; i < array->u.array.count; ++i) {
        const pi_json *item = array->u.array.items[i];
        if (item == NULL || item->type != PI_JSON_STRING) continue;
        const char *raw = item->u.string.ptr;
        if (raw[0] == '!') continue;
        if (raw[0] == '-') {
            const char *remove = raw + 1;
            if (pi_str_startswith(remove, "builtin:")) {
                for (size_t k = 0; k < resources->extensions.count; ++k) {
                    if (strcmp(resources->extensions.items[k], remove) == 0) {
                        free(resources->extensions.items[k]);
                        for (size_t j = k + 1; j < resources->extensions.count; ++j) resources->extensions.items[j - 1] = resources->extensions.items[j];
                        resources->extensions.count--;
                        break;
                    }
                }
            }
            continue;
        }
        if (raw[0] == '+') raw++;
        if (pi_str_startswith(raw, "builtin:")) {
            if (strcmp(key, "extensions") == 0 && !pi_strlist_contains(&resources->extensions, raw)) {
                pi_strlist_push(&resources->extensions, raw);
            }
            continue;
        }
        char *resolved = pi_path_expand_home(raw);
        char *path = pi_path_is_absolute(resolved) ? pi_strdup(resolved) : pi_path_join(base_dir, resolved);
        free(resolved);
        if (strcmp(key, "skills") == 0) {
            scan_skills_dir_meta(resources, path, "local", scope, source_base_dir);
        } else if (strcmp(key, "prompts") == 0) {
            scan_templates_dir_meta(resources, path, "local", scope, source_base_dir);
        } else if (strcmp(key, "extensions") == 0) {
            if (pi_path_is_dir(path)) scan_resource_dir(resources, path, true);
            else add_extension_path(resources, path);
        } else if (strcmp(key, "themes") == 0) {
            scan_resource_dir(resources, path, false);
        }
        free(path);
    }
    (void)is_extension;
}

int pi_ca_resources_load(pi_ca_resources_t *resources, const char *cwd, const char *agent_dir,
                         const pi_ca_settings_t *settings, bool no_context_files,
                         bool no_skills, bool no_prompts, bool no_extensions,
                         const pi_strlist_t *extra_skills, const pi_strlist_t *extra_templates,
                         const pi_strlist_t *extra_extensions, const pi_strlist_t *extra_themes) {
    char *project_dir = pi_path_join(cwd != NULL ? cwd : ".", ".pi");
    if (!no_extensions) {
        pi_strlist_push(&resources->extensions, "builtin:mcp");
        pi_strlist_push(&resources->extensions, "builtin:codemode");
        pi_strlist_push(&resources->extensions, "builtin:tool-search");
    }
    if (!no_context_files) load_context_files(resources, cwd, agent_dir);
    char *agent_system = pi_path_join(agent_dir, "SYSTEM.md");
    char *project_system = pi_path_join(project_dir, "SYSTEM.md");
    if (settings != NULL && settings->project_trusted) {
        resources->system_prompt_file_content = read_first_existing_file(project_system, agent_system);
    } else {
        resources->system_prompt_file_content = read_first_existing_file(agent_system, NULL);
    }
    free(agent_system);
    free(project_system);
    char *agent_append = pi_path_join(agent_dir, "APPEND_SYSTEM.md");
    char *project_append = pi_path_join(project_dir, "APPEND_SYSTEM.md");
    char *append_content = NULL;
    if (settings != NULL && settings->project_trusted) {
        append_content = read_first_existing_file(project_append, agent_append);
    } else {
        append_content = read_first_existing_file(agent_append, NULL);
    }
    free(agent_append);
    free(project_append);
    if (append_content != NULL) resources->append_system_prompt = append_content;

    char *agent_skills = pi_path_join(agent_dir, "skills");
    char *project_skills = pi_path_join(project_dir, "skills");
    char *agent_prompts = pi_path_join(agent_dir, "prompts");
    char *project_prompts = pi_path_join(project_dir, "prompts");
    char *agent_extensions = pi_path_join(agent_dir, "extensions");
    char *project_extensions = pi_path_join(project_dir, "extensions");
    char *agent_themes = pi_path_join(agent_dir, "themes");
    char *project_themes = pi_path_join(project_dir, "themes");

    if (!no_skills) {
        char *home = pi_home_dir();
        char *home_agents = pi_path_join(home, ".agents");
        char *home_agents_skills = pi_path_join(home_agents, "skills");
        scan_skills_dir_meta(resources, home_agents_skills, "auto", "user", home_agents);
        free(home_agents_skills);
        free(home);
        if (settings != NULL && settings->project_trusted) {
            char *project_cwd = pi_path_join(cwd != NULL ? cwd : ".", ".agents");
            char *project_agents = pi_path_join(project_cwd, "skills");
            scan_skills_dir_meta(resources, project_agents, "auto", "project", project_cwd);
            free(project_agents);
            free(project_cwd);
        }
        scan_skills_dir_meta(resources, agent_skills, "auto", "user", agent_dir);
        if (settings != NULL && settings->project_trusted) scan_skills_dir_meta(resources, project_skills, "auto", "project", project_dir);
        if (settings != NULL) {
            load_setting_paths(resources, settings->agents, "skills", agent_dir, false, "user", agent_dir);
            if (settings->project_trusted) load_setting_paths(resources, settings->project, "skills", project_dir, false, "project", project_dir);
        }
    }
    if (extra_skills != NULL) {
        for (size_t i = 0; i < extra_skills->count; ++i) {
            char *path = pi_path_absolute(extra_skills->items[i]);
            char *parent = pi_path_dirname(path);
            if (pi_path_is_dir(path)) scan_skills_dir_meta(resources, path, "local", "temporary", path);
            else add_skill(resources, path, parent, "local", "temporary", parent);
            free(parent);
            free(path);
        }
    }
    if (!no_prompts) {
        scan_templates_dir_meta(resources, agent_prompts, "auto", "user", agent_dir);
        if (settings != NULL && settings->project_trusted) scan_templates_dir_meta(resources, project_prompts, "auto", "project", project_dir);
        if (settings != NULL) {
            load_setting_paths(resources, settings->agents, "prompts", agent_dir, false, "user", agent_dir);
            if (settings->project_trusted) load_setting_paths(resources, settings->project, "prompts", project_dir, false, "project", project_dir);
        }
    }
    if (extra_templates != NULL) {
        for (size_t i = 0; i < extra_templates->count; ++i) {
            char *path = pi_path_absolute(extra_templates->items[i]);
            char *parent = pi_path_dirname(path);
            if (pi_path_is_dir(path)) scan_templates_dir_meta(resources, path, "local", "temporary", path);
            else if (pi_path_is_file(path)) add_template_file(resources, path, "local", "temporary", pi_path_is_dir(path) ? path : parent);
            free(parent);
            free(path);
        }
    }
    if (!no_extensions) {
        scan_resource_dir(resources, agent_extensions, true);
        if (settings != NULL && settings->project_trusted) scan_resource_dir(resources, project_extensions, true);
        if (settings != NULL) {
            load_setting_paths(resources, settings->agents, "extensions", agent_dir, true, "user", agent_dir);
            if (settings->project_trusted) load_setting_paths(resources, settings->project, "extensions", project_dir, true, "project", project_dir);
        }
    }
    if (extra_extensions != NULL) {
        for (size_t i = 0; i < extra_extensions->count; ++i) {
            char *path = pi_path_expand_home(extra_extensions->items[i]);
            add_extension_path(resources, path);
            free(path);
        }
    }
    scan_resource_dir(resources, agent_themes, false);
    if (settings != NULL && settings->project_trusted) scan_resource_dir(resources, project_themes, false);
    if (settings != NULL) {
        load_setting_paths(resources, settings->agents, "themes", agent_dir, false, "user", agent_dir);
        if (settings->project_trusted) load_setting_paths(resources, settings->project, "themes", project_dir, false, "project", project_dir);
    }
    if (extra_themes != NULL) {
        for (size_t i = 0; i < extra_themes->count; ++i) scan_resource_dir(resources, extra_themes->items[i], false);
    }


    free(project_dir);
    free(agent_skills);
    free(project_skills);
    free(agent_prompts);
    free(project_prompts);
    free(agent_extensions);
    free(project_extensions);
    free(agent_themes);
    free(project_themes);
    return 0;
}

static void xml_append_escaped(pi_buf_t *buf, const char *text) {
    if (text == NULL) return;
    for (const char *p = text; *p != '\0'; ++p) {
        switch (*p) {
            case '&': pi_buf_append(buf, "&amp;"); break;
            case '<': pi_buf_append(buf, "&lt;"); break;
            case '>': pi_buf_append(buf, "&gt;"); break;
            case '"': pi_buf_append(buf, "&quot;"); break;
            case '\'': pi_buf_append(buf, "&apos;"); break;
            default: pi_buf_append_char(buf, *p); break;
        }
    }
}

static char *format_skills_for_reader(const pi_ca_resources_t *resources, const char *reader) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    bool any = false;
    for (size_t i = 0; i < resources->skill_count; ++i) {
        if (!resources->skills[i].disable_model_invocation) { any = true; break; }
    }
    if (!any) return pi_buf_steal(&buf);
    pi_buf_append(&buf, "The following skills provide specialized instructions for specific tasks.\n");
    if (reader != NULL && strcmp(reader, "read") == 0) {
        pi_buf_append(&buf, "Use the read tool to load a skill's file when the task matches its description.\n");
    } else if (reader != NULL && strcmp(reader, "bash") == 0) {
        pi_buf_append(&buf, "Use bash to load a skill's file when the task matches its description.\n");
    } else {
        pi_buf_append(&buf, "Load a skill's file when the task matches its description.\n");
    }
    pi_buf_append(&buf, "Resolve relative paths against the skill's directory (parent of SKILL.md). Use absolute paths in tool calls.\n\n<available_skills>");
    for (size_t i = 0; i < resources->skill_count; ++i) {
        const pi_ca_skill_t *skill = &resources->skills[i];
        if (skill->disable_model_invocation) continue;
        pi_buf_append(&buf, "\n  <skill>\n    <name>");
        xml_append_escaped(&buf, skill->name);
        pi_buf_append(&buf, "</name>\n    <description>");
        xml_append_escaped(&buf, skill->description);
        pi_buf_append(&buf, "</description>\n    <location>");
        xml_append_escaped(&buf, skill->file_path);
        pi_buf_append(&buf, "</location>\n  </skill>");
    }
    pi_buf_append(&buf, "\n</available_skills>");
    return pi_buf_steal(&buf);
}

char *pi_ca_format_skills(const pi_ca_resources_t *resources) {
    return format_skills_for_reader(resources, "read");
}

static char *ca_package_dir(void) {
    const char *env = getenv("PI_PACKAGE_DIR");
    if (env != NULL && env[0] != '\0') return pi_path_absolute(env);
    char exe[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (len > 0) {
        exe[len] = '\0';
        char *dir = pi_path_dirname(exe);
        char *parent = pi_path_dirname(dir);
        char *readme = pi_path_join(parent, "README.md");
        bool has_readme = pi_path_is_file(readme);
        free(readme);
        if (has_readme) { free(dir); return parent; }
        free(parent);
        return dir;
    }
    return pi_path_absolute(".");
}

static void sections_set_wrapped(pi_json *sections, const char *name, const char *content) {
    if (sections == NULL || content == NULL || content[0] == '\0') return;
    if (strcmp(name, "preamble") == 0) {
        pi_json_object_set_cstr(sections, name, content);
        return;
    }
    char *wrapped = pi_asprintf("<%s>\n%s\n</%s>", name, content, name);
    pi_json_object_set_cstr(sections, name, wrapped);
    free(wrapped);
}

pi_json *pi_ca_build_system_sections(const pi_ca_resources_t *resources, const char *cwd,
                                     const char *custom_prompt, const char *append_prompt,
                                     const char *model_name, const char *model_provider,
                                     const char *model_id, const pi_ca_tool_selection_t *selection,
                                     const char *extra_instructions) {
    pi_json *sections = pi_json_new_object();
    const char *preamble = custom_prompt;
    if ((preamble == NULL || preamble[0] == '\0') && resources != NULL) {
        preamble = resources->system_prompt_file_content;
    }
    bool custom = preamble != NULL && preamble[0] != '\0';
    if (!custom) {
        preamble = "You are a coding assistant running inside pi, a coding agent harness. Help users inspect files, run commands, and modify code.";
    }
    pi_json_object_set_cstr(sections, "preamble", preamble);
    if (!custom) {
        pi_buf_t tools_buf;
        pi_buf_init(&tools_buf);
        size_t tool_count = 0;
        const pi_ca_tool_def_t *tools = pi_ca_tools_all(&tool_count);
        int visible = 0;
        for (size_t i = 0; i < tool_count; ++i) {
            if (selection != NULL && !pi_ca_tool_selection_enabled(selection, tools[i].name)) continue;
            if (tools[i].snippet == NULL || tools[i].snippet[0] == '\0') continue;
            if (visible > 0) pi_buf_append_char(&tools_buf, '\n');
            pi_buf_appendf(&tools_buf, "- %s: %s", tools[i].name, tools[i].snippet);
            visible++;
        }
        if (visible == 0) pi_buf_append(&tools_buf, "(none)");
        pi_buf_append(&tools_buf, "\n\nAdditional tools may be available.");
        sections_set_wrapped(sections, "tools", pi_buf_cstr(&tools_buf));
        pi_buf_free(&tools_buf);

        pi_buf_t rules_buf;
        pi_buf_init(&rules_buf);
        pi_strlist_t rules;
        pi_strlist_init(&rules);
        bool has_bash = selection != NULL && selection->bash;
        bool has_powershell = selection != NULL && selection->powershell;
        bool has_search = selection != NULL && (selection->grep || selection->find || selection->ls);
        if ((has_bash || has_powershell) && !has_search) {
            pi_strlist_push(&rules, has_powershell && !has_bash
                ? "Use PowerShell for file operations like listing, searching, and finding files"
                : "Use bash for file operations like ls, rg, find");
        }
        for (size_t i = 0; i < tool_count; ++i) {
            if (selection != NULL && !pi_ca_tool_selection_enabled(selection, tools[i].name)) continue;
            if (tools[i].guidelines == NULL || tools[i].guidelines[0] == '\0') continue;
            char *copy = pi_strdup(tools[i].guidelines);
            char *save = NULL;
            for (char *line = strtok_r(copy, "\n", &save); line != NULL; line = strtok_r(NULL, "\n", &save)) {
                char *trimmed = pi_str_trim(line);
                if (trimmed[0] != '\0') pi_strlist_push(&rules, trimmed);
            }
            free(copy);
        }
        pi_strlist_push(&rules, "Be concise in your responses");
        pi_strlist_push(&rules, "Show file paths clearly when working with files");
        int rule_lines = 0;
        for (size_t i = 0; i < rules.count; ++i) {
            char *rule = pi_str_trim(rules.items[i]);
            if (rule[0] == '\0') continue;
            bool dup = false;
            for (size_t j = 0; j < i; ++j) {
                char *prev = pi_str_trim(rules.items[j]);
                if (strcmp(rule, prev) == 0) dup = true;
            }
            if (dup) continue;
            if (rule_lines++ > 0) pi_buf_append_char(&rules_buf, '\n');
            pi_buf_appendf(&rules_buf, "- %s", rule);
        }
        pi_strlist_free(&rules);
        sections_set_wrapped(sections, "rules", pi_buf_cstr(&rules_buf));
        pi_buf_free(&rules_buf);

        char *package_dir = ca_package_dir();
        char *docs = pi_asprintf(
            "Pi documentation (read only when the user asks about the harness itself, its SDK, extensions, themes, skills, or TUI):\n"
            "- Main documentation: %s/README.md\n"
            "- Additional docs: %s/docs\n"
            "- Examples: %s/examples (extensions, custom tools, SDK)\n"
            "- When reading pi docs or examples, resolve docs/... under Additional docs and examples/... under Examples, not the current working directory\n"
            "- When asked about: extensions (docs/extensions.md, examples/extensions/), themes (docs/themes.md), skills (docs/skills.md), prompt templates (docs/prompt-templates.md), TUI components (docs/tui.md), keybindings (docs/keybindings.md), SDK integrations (docs/sdk.md), custom providers (docs/custom-provider.md), adding models (docs/models.md), packages (docs/packages.md), environment variables (docs/environment-variables.md), MCP servers (docs/mcp.md), codemode scripts and non-LLM models such as classifiers and image models (docs/codemode.md)\n"
            "- Before implementing harness changes, read the relevant docs and examples in full, following related cross-references.",
            package_dir, package_dir, package_dir);
        sections_set_wrapped(sections, "docs", docs);
        free(docs);
        free(package_dir);
    }
    pi_buf_t addendum;
    pi_buf_init(&addendum);
    if (resources != NULL && resources->append_system_prompt != NULL && resources->append_system_prompt[0] != '\0') {
        pi_buf_append(&addendum, resources->append_system_prompt);
    }
    const char *extra = append_prompt;
    if (extra != NULL && extra[0] != '\0') {
        if (addendum.len > 0) pi_buf_append(&addendum, "\n\n");
        pi_buf_append(&addendum, extra);
    }
    if (extra_instructions != NULL && extra_instructions[0] != '\0') {
        if (addendum.len > 0) pi_buf_append(&addendum, "\n\n");
        pi_buf_append(&addendum, extra_instructions);
    }
    if (addendum.len > 0) sections_set_wrapped(sections, "addendum", pi_buf_cstr(&addendum));
    pi_buf_free(&addendum);
    if (resources != NULL && resources->context_file_count > 0) {
        pi_buf_t ctx;
        pi_buf_init(&ctx);
        pi_buf_append(&ctx, "Project-specific instructions and guidelines:");
        for (size_t i = 0; i < resources->context_file_count; ++i) {
            pi_buf_appendf(&ctx, "\n\n<project_instructions path=\"%s\">\n%s\n</project_instructions>",
                           resources->context_files[i].path, resources->context_files[i].content);
        }
        sections_set_wrapped(sections, "project_context", pi_buf_cstr(&ctx));
        pi_buf_free(&ctx);
    }
    if (resources != NULL && resources->skill_count > 0) {
        const char *reader = NULL;
        if (selection != NULL && (selection->read || selection->bash)) {
            reader = selection->read ? "read" : "bash";
        } else if (selection == NULL) {
            reader = "read";
        } else {
            reader = "indirect";
        }
        char *skills = format_skills_for_reader(resources, reader);
        if (skills != NULL && skills[0] != '\0') {
            sections_set_wrapped(sections, "skills", skills);
        }
        free(skills);
    }
    if (model_name != NULL || model_id != NULL) {
        const char *name = model_name != NULL ? model_name : model_id;
        char *content = NULL;
        if (model_id != NULL && strcmp(name, model_id) != 0) {
            content = pi_asprintf("You are powered by the model %s (id: %s, provider: %s).",
                                  name, model_id, model_provider != NULL ? model_provider : "");
        } else {
            content = pi_asprintf("You are powered by the model %s (provider: %s).",
                                  name, model_provider != NULL ? model_provider : "");
        }
        sections_set_wrapped(sections, "model", content);
        free(content);
    }
    if (cwd != NULL && cwd[0] != '\0') {
        char *slash_cwd = pi_strdup(cwd);
        for (char *p = slash_cwd; *p != '\0'; ++p) if (*p == '\\') *p = '/';
        sections_set_wrapped(sections, "cwd", slash_cwd);
        free(slash_cwd);
    }
    return sections;
}

char *pi_ca_build_system_prompt(const pi_ca_resources_t *resources, const char *cwd,
                                const char *custom_prompt, const char *append_prompt,
                                const char *model_name, const char *model_provider,
                                const char *model_id, const pi_ca_tool_selection_t *selection,
                                const char *extra_instructions) {
    pi_json *sections = pi_ca_build_system_sections(resources, cwd, custom_prompt, append_prompt,
                                                    model_name, model_provider, model_id, selection,
                                                    extra_instructions);
    pi_buf_t prompt;
    pi_buf_init(&prompt);
    for (size_t i = 0; i < sections->u.object.count; ++i) {
        const pi_json_pair *pair = &sections->u.object.pairs[i];
        if (pair->value == NULL || pair->value->type != PI_JSON_STRING) continue;
        if (prompt.len > 0) pi_buf_append(&prompt, "\n\n");
        pi_buf_append_n(&prompt, pair->value->u.string.ptr, pair->value->u.string.len);
    }
    pi_json_free(sections);
    return pi_buf_steal(&prompt);
}

typedef struct arg_list {
    char **items;
    size_t count;
} arg_list_t;

static arg_list_t parse_args(const char *text) {
    arg_list_t list;
    memset(&list, 0, sizeof(list));
    size_t cap = 0;
    const char *p = text;
    while (*p != '\0') {
        while (*p != '\0' && strchr(" \t\n", *p) != NULL) p++;
        if (*p == '\0') break;
        pi_buf_t buf;
        pi_buf_init(&buf);
        char quote = 0;
        while (*p != '\0') {
            char c = *p;
            if (quote != 0) {
                if (c == '\\' && p[1] == quote) {
                    pi_buf_append_char(&buf, quote);
                    p += 2;
                    continue;
                }
                if (c == quote) { quote = 0; p++; continue; }
                pi_buf_append_char(&buf, c);
                p++;
            } else {
                if ((c == '"' || c == '\'') && buf.len == 0) {
                    quote = c;
                    p++;
                    continue;
                }
                if (strchr(" \t\n", c) != NULL) break;
                pi_buf_append_char(&buf, c);
                p++;
            }
        }
        if (list.count == cap) {
            cap = cap == 0 ? 8 : cap * 2;
            list.items = pi_realloc(list.items, cap * sizeof(char *));
        }
        list.items[list.count++] = pi_buf_steal(&buf);
    }
    return list;
}

static void arg_list_free(arg_list_t *list) {
    for (size_t i = 0; i < list->count; ++i) free(list->items[i]);
    free(list->items);
}

static char *substitute_template_args(const char *content, char **args, size_t arg_count) {
    pi_buf_t all;
    pi_buf_init(&all);
    for (size_t i = 0; i < arg_count; ++i) {
        if (i > 0) pi_buf_append_char(&all, ' ');
        pi_buf_append(&all, args[i]);
    }
    pi_buf_t out;
    pi_buf_init(&out);
    const char *p = content;
    while (*p != '\0') {
        if (*p == '$') {
            if (p[1] == '{') {
                const char *end = strchr(p + 2, '}');
                if (end != NULL) {
                    char *expr = pi_strndup(p + 2, (size_t)(end - p - 2));
                    char *colon = strstr(expr, ":-");
                    char *value = NULL;
                    if (colon != NULL) {
                        *colon = '\0';
                        const char *target = expr;
                        const char *def = colon + 2;
                        if (strcmp(target, "@") == 0 || strcmp(target, "ARGUMENTS") == 0) {
                            if (all.len > 0) value = pi_strdup(pi_buf_cstr(&all));
                            else value = pi_strdup(def);
                        } else {
                            long index = strtol(target, NULL, 10);
                            if (index >= 1 && (size_t)index <= arg_count && args[index - 1][0] != '\0') value = pi_strdup(args[index - 1]);
                            else value = pi_strdup(def);
                        }
                    } else if (strncmp(expr, "@:", 2) == 0) {
                        char *start_text = expr + 2;
                        char *c2 = strchr(start_text, ':');
                        long start = strtol(start_text, NULL, 10);
                        if (start < 1) start = 1;
                        long length = -1;
                        if (c2 != NULL) length = strtol(c2 + 1, NULL, 10);
                        pi_buf_t slice;
                        pi_buf_init(&slice);
                        for (size_t i = (size_t)(start - 1); i < arg_count; ++i) {
                            if (length >= 0 && (long)(i - (size_t)(start - 1)) >= length) break;
                            if (slice.len > 0) pi_buf_append_char(&slice, ' ');
                            pi_buf_append(&slice, args[i]);
                        }
                        value = pi_buf_steal(&slice);
                    }
                    if (value != NULL) {
                        pi_buf_append(&out, value);
                        free(value);
                    }
                    free(expr);
                    p = end + 1;
                    continue;
                }
            } else if (p[1] == '@' || (isdigit((unsigned char)p[1]))) {
                if (p[1] == '@') {
                    pi_buf_append(&out, pi_buf_cstr(&all));
                    p += 2;
                    continue;
                }
                const char *q = p + 1;
                long index = 0;
                while (isdigit((unsigned char)*q)) { index = index * 10 + (*q - '0'); q++; }
                if (index >= 1 && (size_t)index <= arg_count) pi_buf_append(&out, args[index - 1]);
                p = q;
                continue;
            } else if (strncmp(p, "$ARGUMENTS", 10) == 0) {
                pi_buf_append(&out, pi_buf_cstr(&all));
                p += 10;
                continue;
            }
        }
        pi_buf_append_char(&out, *p++);
    }
    pi_buf_free(&all);
    return pi_buf_steal(&out);
}

char *pi_ca_expand_prompt_template(const pi_ca_resources_t *resources, const char *input, bool *expanded) {
    if (expanded != NULL) *expanded = false;
    if (resources == NULL || input == NULL || input[0] != '/' || input[1] == '/') return NULL;
    const char *space = strchr(input, ' ');
    size_t cmd_len = space != NULL ? (size_t)(space - input - 1) : strlen(input) - 1;
    char *command = pi_strndup(input + 1, cmd_len);
    const char *args_text = space != NULL ? space + 1 : "";
    if (pi_str_startswith(command, "skill:")) {
        const char *skill_name = command + 6;
        for (size_t i = 0; i < resources->skill_count; ++i) {
            if (strcmp(resources->skills[i].name, skill_name) == 0) {
                char *result = pi_strdup(resources->skills[i].body);
                free(command);
                if (expanded != NULL) *expanded = true;
                return result;
            }
        }
    }
    for (size_t i = 0; i < resources->template_count; ++i) {
        if (strcmp(resources->templates[i].name, command) == 0) {
            arg_list_t args = parse_args(args_text);
            char *result = substitute_template_args(resources->templates[i].content, args.items, args.count);
            arg_list_free(&args);
            free(command);
            if (expanded != NULL) *expanded = true;
            return result;
        }
    }
    free(command);
    return NULL;
}

static bool mcp_override_entry(const pi_json *entry) {
    if (entry == NULL || entry->type != PI_JSON_OBJECT) return false;
    if (pi_json_has(entry, "command") || pi_json_has(entry, "url") || pi_json_has(entry, "type")) return false;
    return pi_json_has(entry, "enabled") || pi_json_has(entry, "exposure") || pi_json_has(entry, "toolExposure");
}

int pi_ca_mcp_load_servers(const char *agent_dir, const char *cwd, bool trust_project,
                           pi_json **servers, char **error) {
    if (servers == NULL) return -1;
    *servers = pi_json_new_object();
    char *agent_path = pi_path_join(agent_dir, "mcp.json");
    pi_json *agent_config = pi_mcp_config_load(agent_path);
    free(agent_path);
    pi_json *agent_servers = agent_config != NULL ? pi_json_object_get(agent_config, "mcpServers") : NULL;
    if (agent_servers != NULL && agent_servers->type == PI_JSON_OBJECT) {
        for (size_t i = 0; i < agent_servers->u.object.count; ++i) {
            const pi_json_pair *pair = &agent_servers->u.object.pairs[i];
            if (pair->value == NULL || pair->value->type != PI_JSON_OBJECT) continue;
            if (pi_json_value_bool(pair->value, "enabled", 1)) {
                pi_json_object_set(*servers, pair->key, pi_json_copy(pair->value));
            }
        }
    }
    pi_json_free(agent_config);
    if (trust_project && cwd != NULL) {
        char *project_path = pi_path_join(cwd, ".pi/mcp.json");
        pi_json *project_config = pi_mcp_config_load(project_path);
        free(project_path);
        pi_json *project_servers = project_config != NULL ? pi_json_object_get(project_config, "mcpServers") : NULL;
        if (project_servers != NULL && project_servers->type == PI_JSON_OBJECT) {
            for (size_t i = 0; i < project_servers->u.object.count; ++i) {
                const pi_json_pair *pair = &project_servers->u.object.pairs[i];
                const pi_json *entry = pair->value;
                if (entry == NULL || entry->type != PI_JSON_OBJECT) continue;
                if (mcp_override_entry(entry)) {
                    pi_json *base = pi_json_object_get(*servers, pair->key);
                    if (base == NULL || base->type != PI_JSON_OBJECT) continue;
                    pi_json *merged = pi_json_copy(base);
                    if (pi_json_has(entry, "enabled")) {
                        bool enabled = pi_json_value_bool(entry, "enabled", 1);
                        pi_json_object_set_bool(merged, "enabled", enabled);
                        if (!enabled) {
                            pi_json_free(merged);
                            pi_json_object_remove(*servers, pair->key);
                            continue;
                        }
                    }
                    if (pi_json_has(entry, "exposure")) {
                        pi_json *exposure = pi_json_object_get(entry, "exposure");
                        if (exposure != NULL) pi_json_object_set(merged, "exposure", pi_json_copy(exposure));
                    }
                    if (pi_json_has(entry, "toolExposure")) {
                        pi_json *tool_exposure = pi_json_object_get(entry, "toolExposure");
                        if (tool_exposure != NULL) pi_json_object_set(merged, "toolExposure", pi_json_copy(tool_exposure));
                    }
                    pi_json_object_set(*servers, pair->key, merged);
                } else if (pi_json_value_bool(entry, "enabled", 1)) {
                    pi_json_object_set(*servers, pair->key, pi_json_copy(entry));
                } else {
                    pi_json_object_remove(*servers, pair->key);
                }
            }
        }
        pi_json_free(project_config);
    }
    (void)error;
    return 0;
}

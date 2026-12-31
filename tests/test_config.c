#include "coding_agent.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

int main(void) {
    char temp[] = "/tmp/pi-config-XXXXXX";
    if (mkdtemp(temp) == NULL) { perror("mkdtemp"); return 1; }
    char *agent = pi_path_join(temp, "agent");
    char *project = pi_path_join(temp, "project");
    char *pi_dir = pi_path_join(project, ".pi");
    pi_mkdir_p(agent);
    pi_mkdir_p(pi_dir);
    char *agent_settings = pi_path_join(agent, "settings.json");
    const char *as = "{\"defaultProvider\":\"openai\",\"defaultModel\":\"gpt-4o\",\"defaultTools\":[\"read\",\"bash\"],\"extensions\":[\"a\"],\"compaction\":{\"reserveTokens\":1234}}";
    CHECK(pi_write_file(agent_settings, as, strlen(as)) == 0, "rewrite agent settings");
    char *project_settings = pi_path_join(pi_dir, "settings.json");
    const char *ps = "{\"defaultTools\":[\"-bash\",\"+grep\"],\"extensions\":[\"b\"]}";
    CHECK(pi_write_file(project_settings, ps, strlen(ps)) == 0, "write project settings");
    pi_ca_settings_t settings;
    pi_ca_settings_init(&settings, project, agent, NULL, false, false);
    CHECK(!settings.project_trusted, "project untrusted by default");
    pi_ca_settings_free(&settings);
    pi_ca_settings_init(&settings, project, agent, NULL, true, false);
    CHECK(settings.project_trusted, "project trusted");
    CHECK(strcmp(pi_ca_settings_string(&settings, "defaultProvider", ""), "openai") == 0, "string setting");
    CHECK(pi_ca_settings_int(&settings, "compaction.reserveTokens", 0) == 1234, "nested int setting");
    pi_json *ext = pi_ca_settings_get(&settings, "extensions");
    CHECK(ext != NULL && pi_json_array_count(ext) == 2, "merged extensions");
    pi_json_free(ext);
    /* resources */
    char *agents_md = pi_path_join(agent, "AGENTS.md");
    CHECK(pi_write_file(agents_md, "agent instructions", 18) == 0, "write AGENTS");
    char *project_agents = pi_path_join(project, "AGENTS.md");
    CHECK(pi_write_file(project_agents, "project instructions", 20) == 0, "write project AGENTS");
    char *skill_dir = pi_path_join(pi_dir, "skills/demo");
    pi_mkdir_p(skill_dir);
    char *skill_file = pi_path_join(skill_dir, "SKILL.md");
    const char *skill = "---\nname: demo-skill\ndescription: Demo skill\n---\nSkill body here.\n";
    CHECK(pi_write_file(skill_file, skill, strlen(skill)) == 0, "write skill");
    char *block_dir = pi_path_join(pi_dir, "skills/block-skill");
    pi_mkdir_p(block_dir);
    char *block_file = pi_path_join(block_dir, "SKILL.md");
    const char *block_skill = "---\nname: block-skill\ndescription: |\n  First line with \"quotes\" & stuff.\n  Second line.\n---\nBody.\n";
    CHECK(pi_write_file(block_file, block_skill, strlen(block_skill)) == 0, "write block skill");
    char *prompt_dir = pi_path_join(pi_dir, "prompts");
    pi_mkdir_p(prompt_dir);
    char *tpl_file = pi_path_join(prompt_dir, "greet.md");
    const char *tpl = "---\ndescription: Greet someone\n---\nHello $1, $@!\n";
    CHECK(pi_write_file(tpl_file, tpl, strlen(tpl)) == 0, "write template");
    pi_ca_resources_t resources;
    pi_ca_resources_init(&resources);
    pi_ca_resources_load(&resources, project, agent, &settings, false, false, false, false, NULL, NULL, NULL, NULL);
    CHECK(resources.context_file_count == 2, "context files loaded");
    bool found_demo_skill = false;
    for (size_t i = 0; i < resources.skill_count; ++i) {
        if (strcmp(resources.skills[i].name, "demo-skill") == 0) found_demo_skill = true;
    }
    CHECK(resources.skill_count >= 1 && found_demo_skill, "skill loaded");
    CHECK(resources.template_count >= 1 && strcmp(resources.templates[0].name, "greet") == 0, "template loaded");
    bool expanded = false;
    char *expanded_text = pi_ca_expand_prompt_template(&resources, "/greet Alice Bob", &expanded);
    CHECK(expanded && expanded_text != NULL && strstr(expanded_text, "Hello Alice, Alice Bob!") != NULL, "template expansion");
    free(expanded_text);
    pi_ca_tool_selection_t selection;
    pi_ca_tool_selection_default(&selection);
    char *sys = pi_ca_build_system_prompt(&resources, project, NULL, "extra", "GPT-4o", "openai", "gpt-4o", &selection, NULL);
    CHECK(sys != NULL && strstr(sys, "coding assistant") && strstr(sys, "project instructions") && strstr(sys, "demo-skill") && strstr(sys, "extra"), "system prompt");
    CHECK(strstr(sys, "Pi documentation") && strstr(sys, "collect") == NULL, "system prompt docs section");
    free(sys);
    pi_json *sections = pi_ca_build_system_sections(&resources, project, NULL, NULL, "GPT-4o", "openai", "gpt-4o", &selection, NULL);
    const char *docs = pi_json_value_string(sections, "docs", "");
    const char *tools = pi_json_value_string(sections, "tools", "");
    CHECK(strstr(docs, "<docs>") && strstr(tools, "- read: Read file contents") && strstr(tools, "- bash: Execute bash commands (ls, grep, find, etc.)"), "section alignment");
    pi_json_free(sections);
    char *skills = pi_ca_format_skills(&resources);
    CHECK(skills != NULL && strstr(skills, "demo-skill") != NULL &&
          strstr(skills, "First line with &quot;quotes&quot; &amp; stuff.\nSecond line.") != NULL, "format skills");
    free(skills);
    pi_ca_resources_free(&resources);
    pi_ca_settings_free(&settings);
    /* model catalog custom */
    const char *models = "{\"providers\":{\"local\":{\"baseUrl\":\"http://127.0.0.1:1234/v1\",\"api\":\"openai-completions\",\"models\":[{\"id\":\"local-model\",\"name\":\"Local Model\"}]}}}";
    char *models_path = pi_path_join(agent, "models.json");
    CHECK(pi_write_file(models_path, models, strlen(models)) == 0, "write models.json");
    pi_ca_model_catalog_t catalog;
    pi_ca_catalog_init(&catalog, agent);
    char *error = NULL;
    pi_ai_model_t *found = pi_ca_catalog_find(&catalog, "local-model", "local", NULL, NULL, &error);
    CHECK(found != NULL && strcmp(found->provider, "local") == 0, "catalog find custom");
    pi_ai_model_free(found);
    free(error);
    pi_ca_catalog_free(&catalog);
    free(models_path);
    free(prompt_dir);
    free(tpl_file);
    free(block_file);
    free(block_dir);
    free(skill_dir);
    free(skill_file);
    free(project_agents);
    free(agents_md);
    free(project_settings);
    free(agent_settings);
    free(pi_dir);
    free(project);
    free(agent);
    pi_remove_tree(temp);
    printf("config tests passed\n");
    return 0;
}

/**
 * @file providers.c
 * @brief Implementacao dos provedores OpenSubtitles REST v1 e SubDL REST v1 em C11 puro.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @ingroup csub_providers
 */

#define _POSIX_C_SOURCE 200809L

#include "legendas_providers.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief Compara duas strings ASCII ignorando diferencas de caixa.
 *
 * @param[in] a Primeira string.
 * @param[in] b Segunda string.
 * @return `1` se equivalentes; `0` caso contrario.
 */
static int str_eq_ci(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return 0;
    }
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

/**
 * @brief Verifica se uma string e nula, vazia ou contem apenas espacos em branco.
 *
 * @param[in] value String a verificar.
 * @return `1` se vazia/em branco; `0` caso contrario.
 */
static int is_blank(const char *value)
{
    if (value == NULL) {
        return 1;
    }
    while (*value != '\0') {
        if (!isspace((unsigned char)*value)) {
            return 0;
        }
        ++value;
    }
    return 1;
}

/**
 * @brief Valida e normaliza um hash OpenSubtitles de 16 digitos hexadecimais para minusculas.
 *
 * @param[in]  hash_hex16 Hash de entrada.
 * @param[out] normalized Buffer de 17 bytes que recebe o hash minusculo + NUL.
 * @return `1` se valido; `0` caso contrario.
 */
static int normalize_hex16(const char *hash_hex16, char normalized[17])
{
    if (hash_hex16 == NULL || strlen(hash_hex16) != 16U) {
        return 0;
    }
    for (size_t i = 0; i < 16U; ++i) {
        if (!isxdigit((unsigned char)hash_hex16[i])) {
            return 0;
        }
        normalized[i] = (char)tolower((unsigned char)hash_hex16[i]);
    }
    normalized[16] = '\0';
    return 1;
}

int parse_provider_name(const char *value, SubtitleProvider *provider)
{
    if (value == NULL || provider == NULL) {
        return 0;
    }

    if (str_eq_ci(value, "auto")) {
        *provider = PROVIDER_AUTO;
        return 1;
    }
    if (str_eq_ci(value, "opensubtitles") || str_eq_ci(value, "os")) {
        *provider = PROVIDER_OPENSUBTITLES;
        return 1;
    }
    if (str_eq_ci(value, "subdl") || str_eq_ci(value, "sd")) {
        *provider = PROVIDER_SUBDL;
        return 1;
    }

    return 0;
}

const char *provider_display_name(SubtitleProvider provider)
{
    switch (provider) {
    case PROVIDER_AUTO:
        return "auto";
    case PROVIDER_OPENSUBTITLES:
        return "opensubtitles";
    case PROVIDER_SUBDL:
        return "subdl";
    default:
        return "desconhecido";
    }
}

/**
 * @brief Copia `src` para `dst` se `dst` ainda estiver vazio e `src` nao for vazio.
 *
 * @param[in,out] dst      Buffer de destino.
 * @param[in]     dst_size Capacidade de `dst` em bytes.
 * @param[in]     src      Valor de origem.
 */
static void set_if_empty(char *dst, size_t dst_size, const char *src)
{
    if (dst == NULL || dst_size == 0 || dst[0] != '\0' || src == NULL || src[0] == '\0') {
        return;
    }
    (void)snprintf(dst, dst_size, "%s", src);
}

int load_provider_config_file(const char *path, ProviderConfig *cfg)
{
    if (path == NULL || cfg == NULL) {
        return 0;
    }

    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return 0;
    }

    char line[2048];
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *p = line;
        while (*p != '\0' && isspace((unsigned char)*p)) {
            ++p;
        }
        if (*p == '\0' || *p == '#') {
            continue;
        }
        if (strncmp(p, "export ", 7U) == 0) {
            p += 7U;
            while (*p != '\0' && isspace((unsigned char)*p)) {
                ++p;
            }
        }

        char *eq = strchr(p, '=');
        if (eq == NULL) {
            continue;
        }

        char *key_end = eq;
        while (key_end > p && isspace((unsigned char)key_end[-1])) {
            --key_end;
        }
        *key_end = '\0';

        char *val = eq + 1;
        while (*val != '\0' && isspace((unsigned char)*val)) {
            ++val;
        }
        size_t val_len = strlen(val);
        while (val_len > 0U && isspace((unsigned char)val[val_len - 1U])) {
            val[--val_len] = '\0';
        }
        if (val_len >= 2U
            && ((val[0] == '"' && val[val_len - 1U] == '"')
                || (val[0] == '\'' && val[val_len - 1U] == '\''))) {
            val[val_len - 1U] = '\0';
            ++val;
        }

        if (strcmp(p, "OPENSUBTITLES_API_KEY") == 0) {
            set_if_empty(cfg->opensubtitles_api_key, sizeof(cfg->opensubtitles_api_key), val);
        } else if (strcmp(p, "OPENSUBTITLES_TOKEN") == 0) {
            set_if_empty(cfg->opensubtitles_token, sizeof(cfg->opensubtitles_token), val);
        } else if (strcmp(p, "SUBDL_API_KEY") == 0) {
            set_if_empty(cfg->subdl_api_key, sizeof(cfg->subdl_api_key), val);
        }
    }

    fclose(fp);
    return 1;
}

void load_provider_config(ProviderConfig *cfg)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));

    /* Variaveis de ambiente tem precedencia sobre o arquivo XDG. */
    set_if_empty(cfg->opensubtitles_api_key, sizeof(cfg->opensubtitles_api_key), getenv("OPENSUBTITLES_API_KEY"));
    set_if_empty(cfg->opensubtitles_token, sizeof(cfg->opensubtitles_token), getenv("OPENSUBTITLES_TOKEN"));
    set_if_empty(cfg->subdl_api_key, sizeof(cfg->subdl_api_key), getenv("SUBDL_API_KEY"));

    char config_path[1024];
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg != NULL && xdg[0] != '\0') {
        if (snprintf(config_path, sizeof(config_path), "%s/csub-linux/config", xdg) < (int)sizeof(config_path)) {
            (void)load_provider_config_file(config_path, cfg);
        }
        return;
    }

    const char *home = getenv("HOME");
    if (home != NULL && home[0] != '\0') {
        if (snprintf(config_path, sizeof(config_path), "%s/.config/csub-linux/config", home)
            < (int)sizeof(config_path)) {
            (void)load_provider_config_file(config_path, cfg);
        }
    }
}

int clean_video_search_query(const char *video_stem, char *query_out, size_t query_size)
{
    if (video_stem == NULL || query_out == NULL || query_size < 2U) {
        return 0;
    }

    /* Passo 1: remove grupos entre (), [], {} e normaliza separadores '.' e '_'. */
    char cleaned[512];
    size_t out_idx = 0;
    int depth_paren = 0;
    int depth_brack = 0;
    int depth_brace = 0;
    int prev_space = 1;

    for (size_t i = 0; video_stem[i] != '\0' && out_idx + 1U < sizeof(cleaned); ++i) {
        const char ch = video_stem[i];
        if (ch == '(') {
            ++depth_paren;
            continue;
        }
        if (ch == ')' && depth_paren > 0) {
            --depth_paren;
            continue;
        }
        if (ch == '[') {
            ++depth_brack;
            continue;
        }
        if (ch == ']' && depth_brack > 0) {
            --depth_brack;
            continue;
        }
        if (ch == '{') {
            ++depth_brace;
            continue;
        }
        if (ch == '}' && depth_brace > 0) {
            --depth_brace;
            continue;
        }
        if (depth_paren > 0 || depth_brack > 0 || depth_brace > 0) {
            continue;
        }

        const char norm = (ch == '.' || ch == '_') ? ' ' : ch;
        if (isspace((unsigned char)norm)) {
            if (!prev_space) {
                cleaned[out_idx++] = ' ';
                prev_space = 1;
            }
        } else {
            cleaned[out_idx++] = norm;
            prev_space = 0;
        }
    }

    while (out_idx > 0U && isspace((unsigned char)cleaned[out_idx - 1U])) {
        --out_idx;
    }
    cleaned[out_idx] = '\0';

    /* Fallback: se tudo estava entre colchetes/parenteses, usa o stem normalizado. */
    if (out_idx == 0U) {
        prev_space = 1;
        for (size_t i = 0; video_stem[i] != '\0' && out_idx + 1U < sizeof(cleaned); ++i) {
            const char ch = video_stem[i];
            const char norm = (ch == '.' || ch == '_') ? ' ' : ch;
            if (isspace((unsigned char)norm)) {
                if (!prev_space) {
                    cleaned[out_idx++] = ' ';
                    prev_space = 1;
                }
            } else {
                cleaned[out_idx++] = norm;
                prev_space = 0;
            }
        }
        while (out_idx > 0U && isspace((unsigned char)cleaned[out_idx - 1U])) {
            --out_idx;
        }
        cleaned[out_idx] = '\0';
    }

    if (out_idx == 0U) {
        return 0;
    }

    const int written = snprintf(query_out, query_size, "%s", cleaned);
    return written > 0 && (size_t)written < query_size;
}

int url_encode_query_param(const char *input, char *output, size_t output_size)
{
    static const char hex[] = "0123456789ABCDEF";
    if (input == NULL || output == NULL || output_size == 0) {
        return 0;
    }

    size_t out_idx = 0;
    for (size_t i = 0; input[i] != '\0'; ++i) {
        const unsigned char ch = (unsigned char)input[i];
        const int unreserved = isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~';
        if (unreserved) {
            if (out_idx + 1U >= output_size) {
                return 0;
            }
            output[out_idx++] = (char)ch;
        } else {
            if (out_idx + 3U >= output_size) {
                return 0;
            }
            output[out_idx++] = '%';
            output[out_idx++] = hex[(ch >> 4) & 0x0FU];
            output[out_idx++] = hex[ch & 0x0FU];
        }
    }

    output[out_idx] = '\0';
    return 1;
}

const char *opensubtitles_language_code(unsigned int language_code)
{
    switch (language_code) {
    case LEGENDAS_LANG_PT_BR:
        return "pt-br";
    case LEGENDAS_LANG_PT_PT:
        return "pt-pt";
    case LEGENDAS_LANG_EN:
        return "en";
    default:
        return NULL;
    }
}

const char *subdl_language_code(unsigned int language_code)
{
    switch (language_code) {
    case LEGENDAS_LANG_PT_BR:
        return "BR_PT";
    case LEGENDAS_LANG_PT_PT:
        return "PT";
    case LEGENDAS_LANG_EN:
        return "EN";
    default:
        return NULL;
    }
}

int build_opensubtitles_search_url(
    const char *hash_hex16,
    unsigned int language_code,
    char *url_output,
    size_t url_size)
{
    char norm[17];
    const char *lang = opensubtitles_language_code(language_code);
    if (!normalize_hex16(hash_hex16, norm)
        || lang == NULL
        || url_output == NULL
        || url_size == 0) {
        return 0;
    }

    /* Parametros em ordem alfabetica (languages < moviehash) para evitar 301 no gateway. */
    const int written = snprintf(
        url_output,
        url_size,
        "https://api.opensubtitles.com/api/v1/subtitles?languages=%s&moviehash=%s",
        lang,
        norm);
    return written >= 0 && (size_t)written < url_size;
}

int build_opensubtitles_query_url(
    const char *query,
    unsigned int language_code,
    char *url_output,
    size_t url_size)
{
    const char *lang = opensubtitles_language_code(language_code);
    if (is_blank(query) || lang == NULL || url_output == NULL || url_size == 0) {
        return 0;
    }

    char encoded_query[1024];
    if (!url_encode_query_param(query, encoded_query, sizeof(encoded_query))) {
        return 0;
    }

    /* Parametros em ordem alfabetica (languages < query). */
    const int written = snprintf(
        url_output,
        url_size,
        "https://api.opensubtitles.com/api/v1/subtitles?languages=%s&query=%s",
        lang,
        encoded_query);
    return written >= 0 && (size_t)written < url_size;
}

int build_opensubtitles_download_request(
    const char *file_id,
    char *url_output,
    size_t url_size,
    char *body_output,
    size_t body_size)
{
    if (file_id == NULL
        || file_id[0] == '\0'
        || url_output == NULL
        || url_size == 0
        || body_output == NULL
        || body_size == 0) {
        return 0;
    }

    for (size_t i = 0; file_id[i] != '\0'; ++i) {
        if (!isdigit((unsigned char)file_id[i])) {
            return 0;
        }
    }

    const int url_written = snprintf(
        url_output,
        url_size,
        "https://api.opensubtitles.com/api/v1/download");
    const int body_written = snprintf(
        body_output,
        body_size,
        "{\"file_id\":%s}",
        file_id);

    return url_written >= 0
        && (size_t)url_written < url_size
        && body_written >= 0
        && (size_t)body_written < body_size;
}

/* ---------- Helpers leves de parsing JSON em C11 puro ---------- */

/**
 * @brief Avanca sobre espacos em branco dentro de um trecho JSON.
 */
static const char *json_skip_ws(const char *p, const char *end)
{
    while (p < end && isspace((unsigned char)*p)) {
        ++p;
    }
    return p;
}

/**
 * @brief Avanca sobre uma string JSON entre aspas duplas respeitando escapes.
 */
static int json_skip_string(const char *p, const char *end, const char **after)
{
    if (p >= end || *p != '"') {
        return 0;
    }
    ++p;
    while (p < end) {
        if (*p == '\\') {
            p += 2;
            continue;
        }
        if (*p == '"') {
            *after = p + 1;
            return 1;
        }
        ++p;
    }
    return 0;
}

/**
 * @brief Decodifica uma string JSON entre aspas duplas para um buffer C terminado em NUL.
 */
static int json_decode_string(
    const char *p,
    const char *end,
    char *output,
    size_t output_size,
    const char **after)
{
    if (p >= end || *p != '"' || output == NULL || output_size == 0) {
        return 0;
    }

    ++p;
    size_t out_idx = 0;
    while (p < end) {
        if (*p == '"') {
            output[out_idx] = '\0';
            if (after != NULL) {
                *after = p + 1;
            }
            return 1;
        }

        char ch = *p++;
        if (ch == '\\') {
            if (p >= end) {
                return 0;
            }
            const char esc = *p++;
            switch (esc) {
            case '"':
            case '\\':
            case '/':
                ch = esc;
                break;
            case 'b':
                ch = '\b';
                break;
            case 'f':
                ch = '\f';
                break;
            case 'n':
                ch = '\n';
                break;
            case 'r':
                ch = '\r';
                break;
            case 't':
                ch = '\t';
                break;
            case 'u':
                if (end - p >= 4) {
                    unsigned int code = 0;
                    int ok = 1;
                    for (int k = 0; k < 4; ++k) {
                        const unsigned char h = (unsigned char)p[k];
                        code <<= 4;
                        if (h >= '0' && h <= '9') {
                            code |= (unsigned int)(h - '0');
                        } else if (h >= 'a' && h <= 'f') {
                            code |= (unsigned int)(h - 'a' + 10);
                        } else if (h >= 'A' && h <= 'F') {
                            code |= (unsigned int)(h - 'A' + 10);
                        } else {
                            ok = 0;
                            break;
                        }
                    }
                    p += 4;
                    if (ok && code >= 0x20U && code <= 0x7EU) {
                        ch = (char)code;
                    } else {
                        ch = '?';
                    }
                } else {
                    return 0;
                }
                break;
            default:
                ch = esc;
                break;
            }
        }

        if (out_idx + 1U < output_size) {
            output[out_idx++] = ch;
        }
    }

    return 0;
}

/**
 * @brief Avanca sobre qualquer valor JSON (objeto, array, string, numero ou literal).
 */
static int json_skip_value(const char *p, const char *end, const char **after)
{
    p = json_skip_ws(p, end);
    if (p >= end) {
        return 0;
    }

    if (*p == '"') {
        return json_skip_string(p, end, after);
    }

    if (*p == '{' || *p == '[') {
        const char open_ch = *p;
        const char close_ch = (open_ch == '{') ? '}' : ']';
        int depth = 0;
        while (p < end) {
            if (*p == '"') {
                if (!json_skip_string(p, end, &p)) {
                    return 0;
                }
                continue;
            }
            if (*p == open_ch) {
                ++depth;
            } else if (*p == close_ch) {
                --depth;
                if (depth == 0) {
                    *after = p + 1;
                    return 1;
                }
            }
            ++p;
        }
        return 0;
    }

    while (p < end && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) {
        ++p;
    }
    *after = p;
    return 1;
}

/**
 * @brief Procura uma chave de primeiro nivel dentro de um objeto JSON `{...}`.
 */
static int json_find_member(
    const char *obj_start,
    const char *obj_end,
    const char *key_name,
    const char **val_start,
    const char **val_end)
{
    const char *p = json_skip_ws(obj_start, obj_end);
    if (p >= obj_end || *p != '{') {
        return 0;
    }
    ++p;

    while (p < obj_end) {
        p = json_skip_ws(p, obj_end);
        if (p >= obj_end || *p == '}') {
            return 0;
        }

        char current_key[128];
        if (!json_decode_string(p, obj_end, current_key, sizeof(current_key), &p)) {
            return 0;
        }

        p = json_skip_ws(p, obj_end);
        if (p >= obj_end || *p != ':') {
            return 0;
        }
        ++p;
        p = json_skip_ws(p, obj_end);

        const char *v_start = p;
        const char *v_end = NULL;
        if (!json_skip_value(v_start, obj_end, &v_end)) {
            return 0;
        }

        if (strcmp(current_key, key_name) == 0) {
            *val_start = v_start;
            *val_end = v_end;
            return 1;
        }

        p = json_skip_ws(v_end, obj_end);
        if (p < obj_end && *p == ',') {
            ++p;
        } else {
            return 0;
        }
    }

    return 0;
}

/**
 * @brief Extrai um campo de texto ou inteiro simples de um objeto JSON.
 */
static int json_get_scalar_as_string(
    const char *obj_start,
    const char *obj_end,
    const char *key_name,
    char *output,
    size_t output_size)
{
    const char *vs = NULL;
    const char *ve = NULL;
    if (!json_find_member(obj_start, obj_end, key_name, &vs, &ve)) {
        return 0;
    }

    vs = json_skip_ws(vs, ve);
    if (vs >= ve) {
        return 0;
    }
    if (*vs == '"') {
        return json_decode_string(vs, ve, output, output_size, NULL);
    }
    if ((size_t)(ve - vs) == 4U && memcmp(vs, "null", 4U) == 0) {
        return 0;
    }

    const size_t len = (size_t)(ve - vs);
    if (len == 0 || len >= output_size) {
        return 0;
    }
    memcpy(output, vs, len);
    output[len] = '\0';
    return 1;
}

ParseStatus parse_opensubtitles_search_response(
    const char *json_response,
    SubtitleEntry *entries,
    size_t max_entries,
    size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = 0;
    }

    if (is_blank(json_response)) {
        return PARSE_EMPTY;
    }

    const char *root_start = json_response;
    const char *root_end = json_response + strlen(json_response);
    root_start = json_skip_ws(root_start, root_end);
    if (root_start >= root_end || *root_start != '{') {
        return PARSE_UNRECOGNIZED;
    }

    const char *data_start = NULL;
    const char *data_end = NULL;
    if (!json_find_member(root_start, root_end, "data", &data_start, &data_end)) {
        return PARSE_UNRECOGNIZED;
    }

    const char *p = json_skip_ws(data_start, data_end);
    if (p >= data_end || *p != '[') {
        return PARSE_UNRECOGNIZED;
    }
    ++p;

    size_t count = 0;
    while (p < data_end) {
        p = json_skip_ws(p, data_end);
        if (p >= data_end || *p == ']') {
            break;
        }

        const char *item_start = p;
        const char *item_end = NULL;
        if (!json_skip_value(item_start, data_end, &item_end)) {
            break;
        }

        const char *attr_start = NULL;
        const char *attr_end = NULL;
        if (json_find_member(item_start, item_end, "attributes", &attr_start, &attr_end)) {
            SubtitleEntry entry = {0};

            char upload_date[64] = {0};
            if (json_get_scalar_as_string(attr_start, attr_end, "upload_date", upload_date, sizeof(upload_date))) {
                const size_t date_len = strlen(upload_date) >= 10U ? 10U : strlen(upload_date);
                (void)snprintf(entry.date, sizeof(entry.date), "%.*s", (int)date_len, upload_date);
            }

            char release_name[256] = {0};
            (void)json_get_scalar_as_string(attr_start, attr_end, "release", release_name, sizeof(release_name));

            const char *files_start = NULL;
            const char *files_end = NULL;
            if (json_find_member(attr_start, attr_end, "files", &files_start, &files_end)) {
                const char *fp = json_skip_ws(files_start, files_end);
                if (fp < files_end && *fp == '[') {
                    ++fp;
                    fp = json_skip_ws(fp, files_end);
                    const char *f_end = NULL;
                    if (fp < files_end && *fp == '{' && json_skip_value(fp, files_end, &f_end)) {
                        (void)json_get_scalar_as_string(fp, f_end, "file_id", entry.id, sizeof(entry.id));
                        (void)json_get_scalar_as_string(fp, f_end, "file_name", entry.name, sizeof(entry.name));
                    }
                }
            }

            if (entry.name[0] == '\0' && release_name[0] != '\0') {
                (void)snprintf(entry.name, sizeof(entry.name), "%s", release_name);
            }

            if (entry.id[0] != '\0') {
                if (entries != NULL && count < max_entries) {
                    entries[count] = entry;
                }
                ++count;
                if (max_entries > 0 && count >= max_entries) {
                    break;
                }
            }
        }

        p = json_skip_ws(item_end, data_end);
        if (p < data_end && *p == ',') {
            ++p;
        } else {
            break;
        }
    }

    if (out_count != NULL) {
        *out_count = count;
    }

    return count > 0U ? PARSE_OK : PARSE_NOT_FOUND;
}

int parse_opensubtitles_download_response(
    const char *json_response,
    char *link_output,
    size_t link_size,
    char *name_output,
    size_t name_size)
{
    if (link_output != NULL && link_size > 0) {
        link_output[0] = '\0';
    }
    if (name_output != NULL && name_size > 0) {
        name_output[0] = '\0';
    }

    if (is_blank(json_response) || link_output == NULL || link_size == 0) {
        return 0;
    }

    const char *end = json_response + strlen(json_response);
    const char *start = json_skip_ws(json_response, end);
    if (start >= end || *start != '{') {
        return 0;
    }

    if (!json_get_scalar_as_string(start, end, "link", link_output, link_size)) {
        return 0;
    }

    if (strncmp(link_output, "https://", 8U) != 0) {
        link_output[0] = '\0';
        return 0;
    }

    if (name_output != NULL && name_size > 0) {
        (void)json_get_scalar_as_string(start, end, "file_name", name_output, name_size);
    }

    return 1;
}

/* ---------- SubDL REST API v1 (JSON + ZIP) ---------- */

/**
 * @brief Valida se um caminho relativo de download do SubDL e seguro contra path traversal/injecao.
 */
static int is_safe_subdl_path(const char *path)
{
    if (path == NULL || path[0] != '/' || path[1] == '\0') {
        return 0;
    }
    if (strstr(path, "..") != NULL || strstr(path, "//") != NULL) {
        return 0;
    }
    for (size_t i = 0; path[i] != '\0'; ++i) {
        const unsigned char ch = (unsigned char)path[i];
        if (!isalnum(ch) && ch != '/' && ch != '-' && ch != '_' && ch != '.') {
            return 0;
        }
    }
    return 1;
}

int build_subdl_search_url(
    const char *api_key,
    const char *search_text,
    int use_film_name,
    unsigned int language_code,
    char *url_output,
    size_t url_size)
{
    const char *lang = subdl_language_code(language_code);
    if (is_blank(api_key)
        || is_blank(search_text)
        || lang == NULL
        || url_output == NULL
        || url_size == 0) {
        return 0;
    }

    char enc_key[512];
    char enc_text[1024];
    if (!url_encode_query_param(api_key, enc_key, sizeof(enc_key))
        || !url_encode_query_param(search_text, enc_text, sizeof(enc_text))) {
        return 0;
    }

    const char *param_name = use_film_name ? "film_name" : "file_name";
    const int written = snprintf(
        url_output,
        url_size,
        "https://api.subdl.com/api/v1/subtitles?api_key=%s&%s=%s&languages=%s",
        enc_key,
        param_name,
        enc_text,
        lang);
    return written >= 0 && (size_t)written < url_size;
}

int build_subdl_download_url(
    const char *subtitle_url,
    char *url_output,
    size_t url_size)
{
    if (!is_safe_subdl_path(subtitle_url) || url_output == NULL || url_size == 0) {
        return 0;
    }

    const int written = snprintf(
        url_output,
        url_size,
        "https://dl.subdl.com%s",
        subtitle_url);
    return written >= 0 && (size_t)written < url_size;
}

ParseStatus parse_subdl_search_response(
    const char *json_response,
    SubtitleEntry *entries,
    size_t max_entries,
    size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = 0;
    }

    if (is_blank(json_response)) {
        return PARSE_EMPTY;
    }

    const char *root_end = json_response + strlen(json_response);
    const char *root_start = json_skip_ws(json_response, root_end);
    if (root_start >= root_end || *root_start != '{') {
        return PARSE_UNRECOGNIZED;
    }

    const char *subs_start = NULL;
    const char *subs_end = NULL;
    if (!json_find_member(root_start, root_end, "subtitles", &subs_start, &subs_end)) {
        char status_val[16] = {0};
        if (json_get_scalar_as_string(root_start, root_end, "status", status_val, sizeof(status_val))
            && strcmp(status_val, "true") == 0) {
            return PARSE_NOT_FOUND;
        }
        return PARSE_UNRECOGNIZED;
    }

    const char *p = json_skip_ws(subs_start, subs_end);
    if (p >= subs_end || *p != '[') {
        return PARSE_UNRECOGNIZED;
    }
    ++p;

    size_t count = 0;
    while (p < subs_end) {
        p = json_skip_ws(p, subs_end);
        if (p >= subs_end || *p == ']') {
            break;
        }

        const char *item_start = p;
        const char *item_end = NULL;
        if (!json_skip_value(item_start, subs_end, &item_end)) {
            break;
        }

        if (*item_start == '{') {
            SubtitleEntry entry = {0};

            if (json_get_scalar_as_string(item_start, item_end, "url", entry.id, sizeof(entry.id))
                && is_safe_subdl_path(entry.id)) {
                if (!json_get_scalar_as_string(item_start, item_end, "release_name", entry.name, sizeof(entry.name))
                    || entry.name[0] == '\0') {
                    (void)json_get_scalar_as_string(item_start, item_end, "name", entry.name, sizeof(entry.name));
                }

                char raw_date[64] = {0};
                if (json_get_scalar_as_string(item_start, item_end, "date", raw_date, sizeof(raw_date))
                    && raw_date[0] != '\0') {
                    const size_t dlen = strlen(raw_date) >= 10U ? 10U : strlen(raw_date);
                    (void)snprintf(entry.date, sizeof(entry.date), "%.*s", (int)dlen, raw_date);
                }

                if (entries != NULL && count < max_entries) {
                    entries[count] = entry;
                }
                ++count;
                if (max_entries > 0 && count >= max_entries) {
                    break;
                }
            }
        }

        p = json_skip_ws(item_end, subs_end);
        if (p < subs_end && *p == ',') {
            ++p;
        } else {
            break;
        }
    }

    if (out_count != NULL) {
        *out_count = count;
    }

    return count > 0U ? PARSE_OK : PARSE_NOT_FOUND;
}

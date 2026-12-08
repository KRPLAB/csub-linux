/**
 * @file main.c
 * @brief Cliente CLI do csub-linux para busca e download de legendas via APIs HTTPS publicas.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @details
 * Suporta cadeia prioritaria de provedores publicos (`--provider auto`):
 * 1. OpenSubtitles REST API v1 (`api.opensubtitles.com`, por `moviehash` com fallback para `query`);
 * 2. SubDL REST API v1 (`api.subdl.com`, por `file_name` com fallback para `film_name`).
 *
 * Credenciais podem ser informadas via variaveis de ambiente (`OPENSUBTITLES_API_KEY`,
 * `OPENSUBTITLES_TOKEN`, `SUBDL_API_KEY`) ou em `~/.config/csub-linux/config`.
 *
 * @defgroup csub_cli Interface de Linha de Comando (CLI)
 * @{
 */

#include "legendas_core.h"
#include "legendas_providers.h"
#include "legendas_zip.h"

#include <curl/curl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** @brief Limite maximo aceito para o corpo de uma resposta HTTP/ZIP (16 MiB). */
#define MAX_RESPONSE_SIZE (16U * 1024U * 1024U)

/** @brief User-Agent enviado nas requisicoes HTTPS. */
#define CSUB_USER_AGENT "csub-linux v0.6.0"

/**
 * @brief Subcomando selecionado pelo usuario na linha de comando.
 */
typedef enum {
    CMD_HASH,           /**< Calculo offline do hash OpenSubtitles 64-bit (`hash`). */
    CMD_BEST,           /**< Consulta da melhor legenda sem download (`best`). */
    CMD_TOP10,          /**< Listagem das Top 10 legendas sem download (`top10`). */
    CMD_DOWNLOAD_BEST,  /**< Busca e download da melhor legenda (`download-best`). */
    CMD_DOWNLOAD_TOP10  /**< Busca e download de indices selecionados do Top 10 (`download-top10`). */
} CommandMode;

/**
 * @brief Buffer dinamico usado como destino pelo callback de escrita da `libcurl`.
 */
typedef struct {
    unsigned char *data; /**< Bytes acumulados da resposta (sempre terminados em NUL extra). */
    size_t length;       /**< Quantidade valida de bytes armazenados em `data`. */
} ResponseBuffer;

/**
 * @brief Resultado consolidado de uma busca em um provedor concreto.
 */
typedef struct {
    SubtitleProvider provider;                   /**< Provedor que respondeu. */
    ParseStatus status;                          /**< Estado do parsing. */
    long http_status;                            /**< Codigo HTTP recebido. */
    char error_detail[256];                      /**< Descricao de erro de rede/HTTP, se houver. */
    SubtitleEntry entries[LEGENDAS_TOP10_MAX];   /**< Entradas encontradas (ate 10). */
    size_t count;                                /**< Quantidade valida em `entries`. */
    ResponseBuffer raw_response;                 /**< Corpo bruto da resposta (liberar ao fim). */
} ProviderSearchResult;

/**
 * @brief Callback `CURLOPT_WRITEFUNCTION` que acumula bytes recebidos respeitando `MAX_RESPONSE_SIZE`.
 */
static size_t append_response(char *data, size_t size, size_t count, void *user_data)
{
    ResponseBuffer *response = user_data;
    if (size != 0 && count > SIZE_MAX / size) {
        return 0;
    }

    const size_t incoming = size * count;
    if (incoming > MAX_RESPONSE_SIZE - response->length) {
        return 0;
    }

    unsigned char *resized = realloc(response->data, response->length + incoming + 1U);
    if (resized == NULL) {
        return 0;
    }

    response->data = resized;
    memcpy(response->data + response->length, data, incoming);
    response->length += incoming;
    response->data[response->length] = '\0';
    return incoming;
}

/**
 * @brief Converte o nome textual do subcomando CLI para `CommandMode`.
 */
static int parse_command(const char *value, CommandMode *cmd)
{
    if (strcmp(value, "hash") == 0) {
        *cmd = CMD_HASH;
    } else if (strcmp(value, "best") == 0) {
        *cmd = CMD_BEST;
    } else if (strcmp(value, "top10") == 0) {
        *cmd = CMD_TOP10;
    } else if (strcmp(value, "download-best") == 0) {
        *cmd = CMD_DOWNLOAD_BEST;
    } else if (strcmp(value, "download-top10") == 0) {
        *cmd = CMD_DOWNLOAD_TOP10;
    } else {
        return 0;
    }

    return 1;
}

/**
 * @brief Exibe a ajuda de uso, provedores, configuracao XDG e idiomas suportados em `stderr`.
 */
static void print_usage(const char *program)
{
    fprintf(stderr,
        "Uso:\n"
        "  %s hash <video>\n"
        "  %s [--raw] [--provider <p>] best <video> <idioma>\n"
        "  %s [--raw|--tsv] [--provider <p>] top10 <video> <idioma>\n"
        "  %s [--tsv] [--provider <p>] [--output-dir <dir>] download-best <video> <idioma>\n"
        "  %s [--tsv] [--provider <p>] [--output-dir <dir>] download-top10 <video> <idioma> <indices>\n"
        "\n"
        "Provedores (--provider, padrao: auto):\n"
        "  auto           OpenSubtitles REST v1 -> SubDL REST v1 (conforme chaves configuradas)\n"
        "  opensubtitles  OpenSubtitles REST API v1 (OPENSUBTITLES_API_KEY; opcional OPENSUBTITLES_TOKEN)\n"
        "  subdl          SubDL REST API v1 (SUBDL_API_KEY)\n"
        "\n"
        "Configuracao de chaves (variaveis de ambiente ou ~/.config/csub-linux/config):\n"
        "  OPENSUBTITLES_API_KEY=...\n"
        "  OPENSUBTITLES_TOKEN=...   (opcional)\n"
        "  SUBDL_API_KEY=...\n"
        "\n"
        "Idiomas suportados:\n"
        "  pt-br | br          Portugues (Brasil)\n"
        "  pt-pt | pt-eu | pt  Portugues (Portugal)\n"
        "  en    | eng         Ingles\n"
        "\n"
        "Exemplos de <indices> para download-top10: 1, 1,2 ou all\n",
        program,
        program,
        program,
        program,
        program);
}

/**
 * @brief Imprime um campo textual em formato TSV sanitizando tabulacoes e quebras de linha.
 */
static void print_tsv_field(const char *text)
{
    if (text == NULL) {
        return;
    }
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p == '\t' || *p == '\r' || *p == '\n') {
            putchar(' ');
        } else {
            putchar(*p);
        }
    }
}

/**
 * @brief Escreve o corpo bruto da resposta HTTP em `stdout`, garantindo quebra de linha final.
 */
static int write_raw_response(const ResponseBuffer *response)
{
    if (fwrite(response->data, 1, response->length, stdout) != response->length) {
        fprintf(stderr, "Falha ao escrever a resposta no terminal.\n");
        return 1;
    }
    if (response->length > 0 && response->data[response->length - 1U] != '\n') {
        if (putchar('\n') == EOF) {
            fprintf(stderr, "Falha ao escrever a resposta no terminal.\n");
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Executa uma requisicao HTTPS (`GET` ou `POST`) via `libcurl` restringindo protocolos a HTTPS.
 */
static int perform_https_request(
    CURL *curl,
    const char *url,
    const char *post_body,
    struct curl_slist *extra_headers,
    int follow_redir,
    ResponseBuffer *response,
    long *http_status,
    char *err_buf,
    size_t err_size)
{
    memset(response, 0, sizeof(*response));
    *http_status = 0;
    if (err_buf != NULL && err_size > 0) {
        err_buf[0] = '\0';
    }

    curl_easy_reset(curl);

    CURLcode rc = curl_easy_setopt(curl, CURLOPT_URL, url);
    if (rc == CURLE_OK) {
        rc = curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    }
    if (rc == CURLE_OK) {
        rc = curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    }
    if (rc == CURLE_OK && follow_redir) {
        rc = curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        if (rc == CURLE_OK) {
            rc = curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
        }
    }
    if (rc == CURLE_OK && post_body != NULL) {
        rc = curl_easy_setopt(curl, CURLOPT_POST, 1L);
        if (rc == CURLE_OK) {
            rc = curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_body);
        }
    }
    if (rc == CURLE_OK && extra_headers != NULL) {
        rc = curl_easy_setopt(curl, CURLOPT_HTTPHEADER, extra_headers);
    }
    if (rc == CURLE_OK) {
        rc = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append_response);
    }
    if (rc == CURLE_OK) {
        rc = curl_easy_setopt(curl, CURLOPT_WRITEDATA, response);
    }
    if (rc == CURLE_OK) {
        rc = curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    }
    if (rc == CURLE_OK) {
        rc = curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    }
    if (rc == CURLE_OK) {
        rc = curl_easy_setopt(curl, CURLOPT_USERAGENT, CSUB_USER_AGENT);
    }

    if (rc == CURLE_OK) {
        rc = curl_easy_perform(curl);
    }
    if (rc == CURLE_OK) {
        rc = curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, http_status);
    }

    if (rc != CURLE_OK) {
        if (err_buf != NULL && err_size > 0) {
            (void)snprintf(err_buf, err_size, "%s", curl_easy_strerror(rc));
        }
        free(response->data);
        response->data = NULL;
        response->length = 0;
        return 0;
    }

    return 1;
}

/**
 * @brief Constroi a lista de cabecalhos obrigatorios da API v1 do OpenSubtitles.
 */
static struct curl_slist *build_opensubtitles_headers(
    const char *api_key,
    const char *bearer_token,
    int is_json_post)
{
    char key_hdr[320];
    if (snprintf(key_hdr, sizeof(key_hdr), "Api-Key: %s", api_key) >= (int)sizeof(key_hdr)) {
        return NULL;
    }

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, key_hdr);
    headers = curl_slist_append(headers, "Accept: application/json");
    if (is_json_post) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
    }
    if (bearer_token != NULL && bearer_token[0] != '\0') {
        char auth_hdr[1100];
        if (snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", bearer_token)
            < (int)sizeof(auth_hdr)) {
            headers = curl_slist_append(headers, auth_hdr);
        }
    }
    return headers;
}

/**
 * @brief Salva os bytes baixados (seja ZIP ou arquivo de legenda puro) e reporta o resultado.
 */
static int save_downloaded_payload(
    const ResponseBuffer *payload,
    const char *output_dir,
    const char *video_stem,
    const char *suggested_filename,
    int allow_plain,
    int tsv_output)
{
    const int looks_like_zip = payload->length >= 4U
        && payload->data[0] == 'P'
        && payload->data[1] == 'K'
        && payload->data[2] == 0x03U
        && payload->data[3] == 0x04U;

    if (!looks_like_zip && allow_plain) {
        char saved_path[LEGENDAS_MAX_PATH_LEN];
        const ZipExtractStatus st = save_plain_subtitle_file(
            payload->data,
            payload->length,
            output_dir,
            video_stem,
            suggested_filename,
            saved_path);
        if (st == ZIP_EXTRACT_OK) {
            if (tsv_output) {
                fputs("SAVED\t", stdout);
                print_tsv_field(saved_path);
                putchar('\n');
            } else {
                printf("Legenda salva:\n  %s\n", saved_path);
            }
            return 0;
        }
        fprintf(stderr, "Erro ao salvar legenda em '%s'.\n", output_dir);
        return 1;
    }

    ExtractedFileList extracted;
    const ZipExtractStatus status = extract_subtitles_from_zip(
        payload->data,
        payload->length,
        output_dir,
        video_stem,
        &extracted);

    switch (status) {
    case ZIP_EXTRACT_OK:
        if (tsv_output) {
            for (size_t i = 0; i < extracted.extracted_count; ++i) {
                fputs("SAVED\t", stdout);
                print_tsv_field(extracted.paths[i]);
                putchar('\n');
            }
        } else {
            printf("Legendas salvas (%zu arquivo(s)", extracted.extracted_count);
            if (extracted.skipped_count > 0U) {
                printf(", %zu item(ns) ignorado(s) do ZIP", extracted.skipped_count);
            }
            printf("):\n");
            for (size_t i = 0; i < extracted.extracted_count; ++i) {
                printf("  %s\n", extracted.paths[i]);
            }
        }
        return 0;
    case ZIP_EXTRACT_NOT_ZIP:
        fprintf(stderr, "A resposta do servidor nao e um arquivo ZIP valido (%zu bytes).\n", payload->length);
        return 1;
    case ZIP_EXTRACT_NO_SUBTITLES:
        fprintf(stderr, "O ZIP baixado nao contem nenhum arquivo de legenda suportado.\n");
        return 1;
    case ZIP_EXTRACT_CORRUPT:
        fprintf(stderr, "O ZIP baixado esta corrompido, invalido ou falhou na verificacao CRC-32.\n");
        return 1;
    case ZIP_EXTRACT_LIMIT_EXCEEDED:
        fprintf(stderr, "O ZIP excede os limites de seguranca de tamanho ou quantidade de arquivos.\n");
        return 1;
    case ZIP_EXTRACT_IO_ERROR:
    default:
        fprintf(stderr, "Erro de escrita ao salvar a legenda em '%s'.\n", output_dir);
        return 1;
    }
}

/**
 * @brief Consulta legendas em um provedor concreto (`opensubtitles` ou `subdl`), com fallback textual.
 */
static int query_single_provider(
    CURL *curl,
    SubtitleProvider provider,
    const char *hash_hex,
    const char *video_stem,
    const char *search_query,
    unsigned int language_code,
    const ProviderConfig *cfg,
    ProviderSearchResult *out)
{
    memset(out, 0, sizeof(*out));
    out->provider = provider;
    out->status = PARSE_UNRECOGNIZED;

    char url[2048];

    if (provider == PROVIDER_OPENSUBTITLES) {
        if (cfg->opensubtitles_api_key[0] == '\0') {
            (void)snprintf(out->error_detail, sizeof(out->error_detail), "OPENSUBTITLES_API_KEY ausente");
            return 0;
        }
        if (!build_opensubtitles_search_url(hash_hex, language_code, url, sizeof(url))) {
            return 0;
        }
        struct curl_slist *headers = build_opensubtitles_headers(cfg->opensubtitles_api_key, NULL, 0);
        if (headers == NULL) {
            return 0;
        }

        const int ok = perform_https_request(
            curl, url, NULL, headers, 1, &out->raw_response, &out->http_status,
            out->error_detail, sizeof(out->error_detail));
        if (!ok) {
            curl_slist_free_all(headers);
            return 0;
        }
        if (out->http_status < 200 || out->http_status >= 300) {
            (void)snprintf(out->error_detail, sizeof(out->error_detail),
                "OpenSubtitles retornou HTTP %ld", out->http_status);
            curl_slist_free_all(headers);
            return 1;
        }
        if (out->raw_response.length == 0U) {
            out->status = PARSE_EMPTY;
            curl_slist_free_all(headers);
            return 1;
        }

        out->status = parse_opensubtitles_search_response(
            (const char *)out->raw_response.data,
            out->entries,
            LEGENDAS_TOP10_MAX,
            &out->count);

        /* Fallback automatico para busca por titulo/episodio quando moviehash nao encontrar resultados. */
        if (out->status == PARSE_NOT_FOUND
            && search_query != NULL
            && search_query[0] != '\0'
            && build_opensubtitles_query_url(search_query, language_code, url, sizeof(url))) {
            ResponseBuffer q_resp = {0};
            long q_http = 0;
            char q_err[256] = {0};
            if (perform_https_request(curl, url, NULL, headers, 1, &q_resp, &q_http, q_err, sizeof(q_err))
                && q_http >= 200 && q_http < 300 && q_resp.length > 0U) {
                SubtitleEntry q_entries[LEGENDAS_TOP10_MAX];
                size_t q_count = 0;
                const ParseStatus q_st = parse_opensubtitles_search_response(
                    (const char *)q_resp.data, q_entries, LEGENDAS_TOP10_MAX, &q_count);
                if (q_st == PARSE_OK && q_count > 0U) {
                    free(out->raw_response.data);
                    out->raw_response = q_resp;
                    out->http_status = q_http;
                    out->status = q_st;
                    out->count = q_count;
                    memcpy(out->entries, q_entries, sizeof(q_entries));
                    q_resp.data = NULL;
                }
            }
            free(q_resp.data);
        }

        curl_slist_free_all(headers);
        return 1;
    }

    if (provider == PROVIDER_SUBDL) {
        if (cfg->subdl_api_key[0] == '\0') {
            (void)snprintf(out->error_detail, sizeof(out->error_detail), "SUBDL_API_KEY ausente");
            return 0;
        }

        const char *primary_text = (video_stem != NULL && video_stem[0] != '\0') ? video_stem : search_query;
        if (!build_subdl_search_url(cfg->subdl_api_key, primary_text, 0, language_code, url, sizeof(url))) {
            return 0;
        }

        struct curl_slist *headers = curl_slist_append(NULL, "Accept: application/json");
        const int ok = perform_https_request(
            curl, url, NULL, headers, 1, &out->raw_response, &out->http_status,
            out->error_detail, sizeof(out->error_detail));
        if (!ok) {
            curl_slist_free_all(headers);
            return 0;
        }
        if (out->http_status < 200 || out->http_status >= 300) {
            (void)snprintf(out->error_detail, sizeof(out->error_detail),
                "SubDL retornou HTTP %ld", out->http_status);
            curl_slist_free_all(headers);
            return 1;
        }
        if (out->raw_response.length == 0U) {
            out->status = PARSE_EMPTY;
            curl_slist_free_all(headers);
            return 1;
        }

        out->status = parse_subdl_search_response(
            (const char *)out->raw_response.data,
            out->entries,
            LEGENDAS_TOP10_MAX,
            &out->count);

        /* Fallback automatico de file_name -> film_name com titulo limpo. */
        if (out->status == PARSE_NOT_FOUND
            && search_query != NULL
            && search_query[0] != '\0'
            && build_subdl_search_url(cfg->subdl_api_key, search_query, 1, language_code, url, sizeof(url))) {
            ResponseBuffer f_resp = {0};
            long f_http = 0;
            char f_err[256] = {0};
            if (perform_https_request(curl, url, NULL, headers, 1, &f_resp, &f_http, f_err, sizeof(f_err))
                && f_http >= 200 && f_http < 300 && f_resp.length > 0U) {
                SubtitleEntry f_entries[LEGENDAS_TOP10_MAX];
                size_t f_count = 0;
                const ParseStatus f_st = parse_subdl_search_response(
                    (const char *)f_resp.data, f_entries, LEGENDAS_TOP10_MAX, &f_count);
                if (f_st == PARSE_OK && f_count > 0U) {
                    free(out->raw_response.data);
                    out->raw_response = f_resp;
                    out->http_status = f_http;
                    out->status = f_st;
                    out->count = f_count;
                    memcpy(out->entries, f_entries, sizeof(f_entries));
                    f_resp.data = NULL;
                }
            }
            free(f_resp.data);
        }

        curl_slist_free_all(headers);
        return 1;
    }

    return 0;
}

/**
 * @brief Baixa uma ou mais legendas selecionadas usando o provedor que retornou a busca.
 */
static int download_from_provider(
    CURL *curl,
    SubtitleProvider provider,
    const SubtitleEntry *selected,
    size_t selected_count,
    const ProviderConfig *cfg,
    const char *output_dir,
    const char *video_stem,
    int tsv_output,
    int quiet_errors)
{
    if (selected == NULL || selected_count == 0U) {
        return 1;
    }

    if (provider == PROVIDER_OPENSUBTITLES) {
        int any_saved = 0;
        for (size_t i = 0; i < selected_count; ++i) {
            char req_url[512];
            char req_body[256];
            if (!build_opensubtitles_download_request(
                    selected[i].id, req_url, sizeof(req_url), req_body, sizeof(req_body))) {
                continue;
            }

            struct curl_slist *headers = build_opensubtitles_headers(
                cfg->opensubtitles_api_key, cfg->opensubtitles_token, 1);
            if (headers == NULL) {
                return 1;
            }
            ResponseBuffer meta_resp = {0};
            long meta_status = 0;
            char err_buf[256] = {0};
            const int meta_ok = perform_https_request(
                curl, req_url, req_body, headers, 1, &meta_resp, &meta_status, err_buf, sizeof(err_buf));
            curl_slist_free_all(headers);

            if (!meta_ok || meta_status < 200 || meta_status >= 300 || meta_resp.length == 0U) {
                if (!quiet_errors) {
                    if (!meta_ok && err_buf[0] != '\0') {
                        fprintf(stderr, "Falha de rede no OpenSubtitles /download: %s\n", err_buf);
                    } else {
                        fprintf(stderr,
                            "OpenSubtitles /download retornou HTTP %ld (verifique cota ou OPENSUBTITLES_TOKEN).\n",
                            meta_status);
                    }
                }
                free(meta_resp.data);
                continue;
            }

            char dl_link[1024];
            char suggested_name[256];
            const int parsed = parse_opensubtitles_download_response(
                (const char *)meta_resp.data,
                dl_link,
                sizeof(dl_link),
                suggested_name,
                sizeof(suggested_name));
            free(meta_resp.data);
            if (!parsed) {
                continue;
            }

            ResponseBuffer file_resp = {0};
            long file_status = 0;
            const int file_ok = perform_https_request(
                curl, dl_link, NULL, NULL, 1, &file_resp, &file_status, err_buf, sizeof(err_buf));
            if (file_ok && file_status >= 200 && file_status < 300 && file_resp.length > 0U) {
                if (!tsv_output) {
                    printf("Download [%s] HTTP %ld (%zu bytes)\n",
                        provider_display_name(provider),
                        file_status,
                        file_resp.length);
                }
                if (save_downloaded_payload(
                        &file_resp,
                        output_dir,
                        video_stem,
                        suggested_name[0] != '\0' ? suggested_name : selected[i].name,
                        1,
                        tsv_output) == 0) {
                    any_saved = 1;
                }
            }
            free(file_resp.data);
        }
        return any_saved ? 0 : 1;
    }

    if (provider == PROVIDER_SUBDL) {
        int any_saved = 0;
        struct curl_slist *headers = NULL;
        if (cfg->subdl_api_key[0] != '\0') {
            char key_hdr[320];
            if (snprintf(key_hdr, sizeof(key_hdr), "x-api-key: %s", cfg->subdl_api_key)
                < (int)sizeof(key_hdr)) {
                headers = curl_slist_append(headers, key_hdr);
            }
        }

        for (size_t i = 0; i < selected_count; ++i) {
            char dl_url[512];
            if (!build_subdl_download_url(selected[i].id, dl_url, sizeof(dl_url))) {
                continue;
            }
            ResponseBuffer dl_resp = {0};
            long dl_status = 0;
            char err_buf[256] = {0};
            const int ok = perform_https_request(
                curl, dl_url, NULL, headers, 1, &dl_resp, &dl_status, err_buf, sizeof(err_buf));
            if (ok && dl_status >= 200 && dl_status < 300 && dl_resp.length > 0U) {
                if (!tsv_output) {
                    printf("Download [%s] HTTP %ld (%zu bytes)\n",
                        provider_display_name(provider),
                        dl_status,
                        dl_resp.length);
                }
                if (save_downloaded_payload(
                        &dl_resp, output_dir, video_stem, selected[i].name, 1, tsv_output) == 0) {
                    any_saved = 1;
                }
            } else if (!quiet_errors) {
                fprintf(stderr, "SubDL download falhou (HTTP %ld%s%s).\n",
                    dl_status,
                    err_buf[0] != '\0' ? ": " : "",
                    err_buf);
            }
            free(dl_resp.data);
        }

        curl_slist_free_all(headers);
        return any_saved ? 0 : 1;
    }

    return 1;
}

/**
 * @brief Ponto de entrada do cliente CLI `legendas-search`.
 *
 * @param[in] argc Quantidade de argumentos de linha de comando.
 * @param[in] argv Vetor de argumentos de linha de comando.
 * @retval 0 Sucesso (ou nenhum resultado encontrado de forma conclusiva).
 * @retval 1 Erro de configuracao, I/O, rede, HTTP, ZIP ou JSON invalido.
 * @retval 2 Argumentos de linha de comando invalidos.
 * @retval 3 Resposta HTTP 200 com corpo vazio (inconclusiva).
 */
int main(int argc, char **argv)
{
    int raw_output = 0;
    int tsv_output = 0;
    SubtitleProvider requested_provider = PROVIDER_AUTO;
    const char *custom_output_dir = NULL;
    const char *positional[4];
    size_t positional_count = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--raw") == 0) {
            raw_output = 1;
        } else if (strcmp(argv[i], "--tsv") == 0) {
            tsv_output = 1;
        } else if (strcmp(argv[i], "--output-dir") == 0) {
            if (i + 1 >= argc) {
                print_usage(argv[0]);
                return 2;
            }
            custom_output_dir = argv[++i];
        } else if (strcmp(argv[i], "--provider") == 0) {
            if (i + 1 >= argc || !parse_provider_name(argv[++i], &requested_provider)) {
                print_usage(argv[0]);
                return 2;
            }
        } else if (argv[i][0] == '-' && argv[i][1] == '-') {
            print_usage(argv[0]);
            return 2;
        } else {
            if (positional_count >= 4U) {
                print_usage(argv[0]);
                return 2;
            }
            positional[positional_count++] = argv[i];
        }
    }

    CommandMode cmd;
    if (positional_count < 2U || !parse_command(positional[0], &cmd)) {
        print_usage(argv[0]);
        return 2;
    }

    const char *video_path = positional[1];
    unsigned int language_code = 0;
    const char *selection_spec = NULL;

    if (cmd == CMD_HASH) {
        if (positional_count != 2U) {
            print_usage(argv[0]);
            return 2;
        }
    } else if (cmd == CMD_BEST || cmd == CMD_TOP10 || cmd == CMD_DOWNLOAD_BEST) {
        if (positional_count != 3U || !parse_language_code(positional[2], &language_code)) {
            print_usage(argv[0]);
            return 2;
        }
    } else {
        if (positional_count != 4U || !parse_language_code(positional[2], &language_code)) {
            print_usage(argv[0]);
            return 2;
        }
        selection_spec = positional[3];
    }

    char video_dir[LEGENDAS_MAX_PATH_LEN] = ".";
    char video_stem[512] = {0};
    if (!derive_video_dir_and_stem(video_path, video_dir, sizeof(video_dir), video_stem, sizeof(video_stem))) {
        if (cmd == CMD_DOWNLOAD_BEST || cmd == CMD_DOWNLOAD_TOP10) {
            fprintf(stderr, "Nao foi possivel derivar pasta e nome base de '%s'.\n", video_path);
            return 1;
        }
    }
    const char *output_dir = (custom_output_dir != NULL) ? custom_output_dir : video_dir;

    char search_query[512] = {0};
    if (video_stem[0] != '\0') {
        (void)clean_video_search_query(video_stem, search_query, sizeof(search_query));
    }

    char hash_hex[17];
    if (!opensubtitles_hash_file(video_path, hash_hex)) {
        fprintf(stderr, "Nao foi possivel calcular o hash de 64 bits de '%s'.\n", video_path);
        return 1;
    }

    if (cmd == CMD_HASH) {
        puts(hash_hex);
        return 0;
    }

    ProviderConfig cfg;
    load_provider_config(&cfg);

    SubtitleProvider chain[2];
    size_t chain_len = 0;
    const int is_auto = (requested_provider == PROVIDER_AUTO);

    if (is_auto) {
        if (cfg.opensubtitles_api_key[0] != '\0') {
            chain[chain_len++] = PROVIDER_OPENSUBTITLES;
        }
        if (cfg.subdl_api_key[0] != '\0') {
            chain[chain_len++] = PROVIDER_SUBDL;
        }
        if (chain_len == 0U) {
            fprintf(stderr,
                "Nenhuma chave de API configurada. Crie ~/.config/csub-linux/config com "
                "OPENSUBTITLES_API_KEY=... ou SUBDL_API_KEY=... "
                "(chaves gratuitas em opensubtitles.com e subdl.com).\n");
            return 1;
        }
    } else if (requested_provider == PROVIDER_OPENSUBTITLES) {
        if (cfg.opensubtitles_api_key[0] == '\0') {
            fprintf(stderr,
                "Defina OPENSUBTITLES_API_KEY no ambiente ou em ~/.config/csub-linux/config.\n");
            return 1;
        }
        chain[chain_len++] = PROVIDER_OPENSUBTITLES;
    } else {
        if (cfg.subdl_api_key[0] == '\0') {
            fprintf(stderr,
                "Defina SUBDL_API_KEY no ambiente ou em ~/.config/csub-linux/config.\n");
            return 1;
        }
        chain[chain_len++] = PROVIDER_SUBDL;
    }

    if (!tsv_output) {
        printf("Hash: %s\n", hash_hex);
        printf("Idioma: %s\n", language_display_name(language_code));
    }

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        fprintf(stderr, "Falha ao inicializar libcurl.\n");
        return 1;
    }

    CURL *curl = curl_easy_init();
    if (curl == NULL) {
        fprintf(stderr, "Falha ao criar a requisicao HTTP.\n");
        curl_global_cleanup();
        return 1;
    }

    int result = 0;
    int found_any = 0;
    int any_network_ok = 0;
    int last_was_empty = 0;
    char last_error[256] = {0};

    for (size_t pi = 0; pi < chain_len; ++pi) {
        ProviderSearchResult sr;
        const int net_ok = query_single_provider(
            curl,
            chain[pi],
            hash_hex,
            video_stem,
            search_query,
            language_code,
            &cfg,
            &sr);

        if (sr.error_detail[0] != '\0') {
            (void)snprintf(last_error, sizeof(last_error), "%s", sr.error_detail);
        }

        if (net_ok && sr.http_status >= 200 && sr.http_status < 300) {
            any_network_ok = 1;
            last_was_empty = (sr.status == PARSE_EMPTY);
        }

        if (!is_auto && raw_output && (cmd == CMD_BEST || cmd == CMD_TOP10)) {
            printf("Provedor: %s (HTTP %ld)\n", provider_display_name(sr.provider), sr.http_status);
            if (sr.raw_response.length == 0U) {
                printf("Resposta vazia.\n");
                result = 3;
            } else {
                result = write_raw_response(&sr.raw_response);
            }
            found_any = 1;
            free(sr.raw_response.data);
            break;
        }

        if (sr.status == PARSE_OK && sr.count > 0U) {
            if (!tsv_output) {
                printf("Provedor: %s (HTTP %ld)\n", provider_display_name(sr.provider), sr.http_status);
            }

            if (cmd == CMD_BEST || cmd == CMD_DOWNLOAD_BEST) {
                const SubtitleEntry *entry = &sr.entries[0];
                if (!tsv_output) {
                    printf("Melhor legenda encontrada:\n");
                    if (entry->name[0] != '\0') {
                        printf("  Nome: %s\n", entry->name);
                    }
                    if (entry->id[0] != '\0') {
                        printf("  ID: %s\n", entry->id);
                    }
                    if (entry->date[0] != '\0') {
                        printf("  Data: %s\n", entry->date);
                    }
                }

                if (cmd == CMD_DOWNLOAD_BEST) {
                    const int dl_rc = download_from_provider(
                        curl,
                        sr.provider,
                        entry,
                        1U,
                        &cfg,
                        output_dir,
                        video_stem,
                        tsv_output,
                        is_auto && pi + 1U < chain_len);
                    if (dl_rc != 0 && is_auto && pi + 1U < chain_len) {
                        free(sr.raw_response.data);
                        continue;
                    }
                    result = dl_rc;
                }
            } else {
                if (cmd == CMD_TOP10 && tsv_output) {
                    for (size_t i = 0; i < sr.count; ++i) {
                        printf("%zu\t", i + 1U);
                        print_tsv_field(sr.entries[i].id);
                        putchar('\t');
                        print_tsv_field(sr.entries[i].date);
                        putchar('\t');
                        print_tsv_field(sr.entries[i].name[0] != '\0' ? sr.entries[i].name : "(sem nome)");
                        putchar('\n');
                    }
                } else if (!tsv_output) {
                    printf("Top %zu legendas encontradas:\n", sr.count);
                    for (size_t i = 0; i < sr.count; ++i) {
                        printf("  %zu. %s", i + 1U, sr.entries[i].name[0] != '\0' ? sr.entries[i].name : "(sem nome)");
                        if (sr.entries[i].id[0] != '\0') {
                            printf(" [id=%s]", sr.entries[i].id);
                        }
                        if (sr.entries[i].date[0] != '\0') {
                            printf(" [date=%s]", sr.entries[i].date);
                        }
                        putchar('\n');
                    }
                }

                if (cmd == CMD_DOWNLOAD_TOP10) {
                    size_t selected_indices[LEGENDAS_TOP10_MAX];
                    size_t selected_count = 0;
                    if (!parse_selection_indices(
                            selection_spec, sr.count, selected_indices, LEGENDAS_TOP10_MAX, &selected_count)) {
                        fprintf(stderr, "Selecao invalida '%s'. Use indices entre 1 e %zu (ex.: 1, 1,2 ou all).\n",
                            selection_spec,
                            sr.count);
                        result = 2;
                    } else {
                        SubtitleEntry selected[LEGENDAS_TOP10_MAX];
                        for (size_t i = 0; i < selected_count; ++i) {
                            selected[i] = sr.entries[selected_indices[i]];
                        }
                        result = download_from_provider(
                            curl,
                            sr.provider,
                            selected,
                            selected_count,
                            &cfg,
                            output_dir,
                            video_stem,
                            tsv_output,
                            0);
                    }
                }
            }

            found_any = 1;
            free(sr.raw_response.data);
            break;
        }

        if (!is_auto && sr.status == PARSE_UNRECOGNIZED && sr.raw_response.length > 0U) {
            if (tsv_output) {
                fprintf(stderr, "Resposta nao reconhecida do provedor %s.\n", provider_display_name(sr.provider));
                result = 1;
            } else {
                printf("Provedor: %s (HTTP %ld) — resposta nao reconhecida:\n",
                    provider_display_name(sr.provider),
                    sr.http_status);
                result = write_raw_response(&sr.raw_response);
            }
            found_any = 1;
            free(sr.raw_response.data);
            break;
        }

        free(sr.raw_response.data);
    }

    if (!found_any) {
        if (!any_network_ok) {
            if (last_error[0] != '\0') {
                fprintf(stderr, "Falha ao consultar provedores (%s).\n", last_error);
            } else {
                fprintf(stderr, "Nenhum provedor respondeu com sucesso.\n");
            }
            result = 1;
        } else if (last_was_empty && !is_auto) {
            if (!tsv_output) {
                printf("Resposta vazia; ainda nao e possivel distinguir ausencia de resultados de erro da API.\n");
            }
            result = 3;
        } else {
            if (!tsv_output) {
                printf("Nenhuma legenda compativel encontrada nos provedores consultados.\n");
            }
            result = 0;
        }
    }

    curl_easy_cleanup(curl);
    curl_global_cleanup();
    return result;
}

/** @} */

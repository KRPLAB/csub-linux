/**
 * @file test_core.c
 * @brief Suite de testes unitarios offline para `legendas_core`, `providers` e `zip_extract`.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @defgroup csub_tests Testes Unitarios
 * @{
 */

#define _POSIX_C_SOURCE 200809L

#include "legendas_core.h"
#include "legendas_providers.h"
#include "legendas_zip.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

/** @brief Testa o hash OpenSubtitles em arquivos vazios e menores que 64 KiB. */
static int test_opensubtitles_hash_small_and_empty(void)
{
    FILE *empty = tmpfile();
    if (empty == NULL) {
        perror("tmpfile");
        return 0;
    }

    char digest[17];
    const int empty_ok = opensubtitles_hash_stream(empty, digest)
        && strcmp(digest, "0000000000000000") == 0;
    fclose(empty);
    if (!empty_ok) {
        return 0;
    }

    FILE *small = tmpfile();
    if (small == NULL) {
        perror("tmpfile");
        return 0;
    }

    const unsigned char payload[16] = {
        1, 0, 0, 0, 0, 0, 0, 0,
        2, 0, 0, 0, 0, 0, 0, 0
    };
    if (fwrite(payload, 1, sizeof(payload), small) != sizeof(payload)) {
        fclose(small);
        return 0;
    }

    const int small_ok = opensubtitles_hash_stream(small, digest)
        && strcmp(digest, "0000000000000013") == 0;
    fclose(small);
    return small_ok;
}

/** @brief Testa o hash OpenSubtitles em arquivo >= 128 KiB, verificando que o miolo e ignorado. */
static int test_opensubtitles_hash_large_file(void)
{
    FILE *large = tmpfile();
    if (large == NULL) {
        perror("tmpfile");
        return 0;
    }

    const size_t chunk = 65536U;
    unsigned char *head = malloc(chunk);
    unsigned char *tail = malloc(chunk);
    if (head == NULL || tail == NULL) {
        free(head);
        free(tail);
        fclose(large);
        return 0;
    }

    memset(head, 0x01, chunk);
    memset(tail, 0x02, chunk);
    const unsigned char middle[8] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

    int ok = fwrite(head, 1, chunk, large) == chunk
        && fwrite(middle, 1, sizeof(middle), large) == sizeof(middle)
        && fwrite(tail, 1, chunk, large) == chunk;

    free(head);
    free(tail);

    if (!ok) {
        fclose(large);
        return 0;
    }

    const uint64_t expected = (uint64_t)(chunk + sizeof(middle) + chunk)
        + 8192ULL * UINT64_C(0x0101010101010101)
        + 8192ULL * UINT64_C(0x0202020202020202);
    char expected_hex[17];
    (void)snprintf(expected_hex, sizeof(expected_hex), "%016llx", (unsigned long long)expected);

    char actual_hex[17];
    ok = opensubtitles_hash_stream(large, actual_hex)
        && strcmp(actual_hex, expected_hex) == 0;
    fclose(large);
    return ok;
}

/** @brief Testa o mapeamento de aliases de idioma suportados (PT-BR, PT-PT e EN). */
static int test_language_codes(void)
{
    unsigned int code = 0;

    if (!parse_language_code("pt-br", &code) || code != LEGENDAS_LANG_PT_BR) {
        return 0;
    }
    if (!parse_language_code("PT_BR", &code) || code != LEGENDAS_LANG_PT_BR) {
        return 0;
    }
    if (!parse_language_code("br", &code) || code != LEGENDAS_LANG_PT_BR) {
        return 0;
    }

    if (!parse_language_code("pt-pt", &code) || code != LEGENDAS_LANG_PT_PT) {
        return 0;
    }
    if (!parse_language_code("pt-eu", &code) || code != LEGENDAS_LANG_PT_PT) {
        return 0;
    }
    if (!parse_language_code("pt", &code) || code != LEGENDAS_LANG_PT_PT) {
        return 0;
    }

    if (!parse_language_code("en", &code) || code != LEGENDAS_LANG_EN) {
        return 0;
    }
    if (!parse_language_code("eng", &code) || code != LEGENDAS_LANG_EN) {
        return 0;
    }

    if (parse_language_code("es", &code) || parse_language_code("6", &code) || parse_language_code("", &code)) {
        return 0;
    }

    return strcmp(language_display_name(LEGENDAS_LANG_PT_BR), "Portugues (Brasil)") == 0
        && strcmp(language_display_name(LEGENDAS_LANG_PT_PT), "Portugues (Portugal)") == 0
        && strcmp(language_display_name(LEGENDAS_LANG_EN), "Ingles") == 0;
}

/** @brief Testa parsing de selecao de indices (`1,2`, `all`) e extracao de diretorio/stem de video. */
static int test_selection_and_paths(void)
{
    size_t indices[LEGENDAS_TOP10_MAX];
    size_t count = 0;

    if (!parse_selection_indices("2,1,2", 3U, indices, LEGENDAS_TOP10_MAX, &count)
        || count != 2U || indices[0] != 1U || indices[1] != 0U) {
        return 0;
    }

    if (!parse_selection_indices("all", 3U, indices, LEGENDAS_TOP10_MAX, &count)
        || count != 3U || indices[0] != 0U || indices[1] != 1U || indices[2] != 2U) {
        return 0;
    }

    if (parse_selection_indices("0", 3U, indices, LEGENDAS_TOP10_MAX, &count)
        || parse_selection_indices("4", 3U, indices, LEGENDAS_TOP10_MAX, &count)
        || parse_selection_indices("1,", 3U, indices, LEGENDAS_TOP10_MAX, &count)
        || parse_selection_indices("abc", 3U, indices, LEGENDAS_TOP10_MAX, &count)) {
        return 0;
    }

    char dir[256];
    char stem[256];
    if (!derive_video_dir_and_stem(
            "/home/user/Movies/Sample (2004).1080p.mkv",
            dir, sizeof(dir), stem, sizeof(stem))
        || strcmp(dir, "/home/user/Movies") != 0
        || strcmp(stem, "Sample (2004).1080p") != 0) {
        return 0;
    }

    if (!derive_video_dir_and_stem("video.mp4", dir, sizeof(dir), stem, sizeof(stem))
        || strcmp(dir, ".") != 0
        || strcmp(stem, "video") != 0) {
        return 0;
    }

    if (!derive_video_dir_and_stem("/movie.mkv", dir, sizeof(dir), stem, sizeof(stem))
        || strcmp(dir, "/") != 0
        || strcmp(stem, "movie") != 0) {
        return 0;
    }

    return 1;
}

/** @brief Descricao de uma entrada sintetica usada para montar arquivos ZIP em memoria nos testes. */
typedef struct {
    const char *name;          /**< Nome da entrada dentro do ZIP. */
    const unsigned char *data; /**< Conteudo nao comprimido da entrada. */
    size_t size;               /**< Tamanho em bytes de `data`. */
    uint16_t method;           /**< Metodo ZIP (`0` = Stored, `8` = Deflate). */
} ZipTestEntry;

/** @brief Grava um `uint16_t` little-endian em `buf[*pos]` e avanca `*pos`. */
static void push_u16(unsigned char *buf, size_t *pos, uint16_t v)
{
    buf[(*pos)++] = (unsigned char)(v & 0xFFU);
    buf[(*pos)++] = (unsigned char)((v >> 8) & 0xFFU);
}

/** @brief Grava um `uint32_t` little-endian em `buf[*pos]` e avanca `*pos`. */
static void push_u32(unsigned char *buf, size_t *pos, uint32_t v)
{
    buf[(*pos)++] = (unsigned char)(v & 0xFFU);
    buf[(*pos)++] = (unsigned char)((v >> 8) & 0xFFU);
    buf[(*pos)++] = (unsigned char)((v >> 16) & 0xFFU);
    buf[(*pos)++] = (unsigned char)((v >> 24) & 0xFFU);
}

/** @brief Constroi um arquivo ZIP completo em memoria (Local File Headers + Central Directory + EOCD). */
static size_t build_test_zip(
    const ZipTestEntry *entries,
    size_t count,
    unsigned char *out,
    size_t out_cap)
{
    size_t pos = 0;
    uint32_t offsets[16];
    uint32_t crcs[16];
    uint32_t comp_sizes[16];

    for (size_t i = 0; i < count; ++i) {
        const size_t name_len = strlen(entries[i].name);
        unsigned char compressed[4096];
        const unsigned char *payload = entries[i].data;
        size_t payload_len = entries[i].size;

        if (entries[i].method == 8U) {
            z_stream zs;
            memset(&zs, 0, sizeof(zs));
            if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
                return 0;
            }
            zs.next_in = (Bytef *)(uintptr_t)entries[i].data;
            zs.avail_in = (uInt)entries[i].size;
            zs.next_out = compressed;
            zs.avail_out = (uInt)sizeof(compressed);
            const int rc = deflate(&zs, Z_FINISH);
            payload_len = (size_t)zs.total_out;
            deflateEnd(&zs);
            if (rc != Z_STREAM_END) {
                return 0;
            }
            payload = compressed;
        }

        offsets[i] = (uint32_t)pos;
        crcs[i] = (uint32_t)crc32(crc32(0L, Z_NULL, 0), entries[i].data, (uInt)entries[i].size);
        comp_sizes[i] = (uint32_t)payload_len;

        if (pos + 30U + name_len + payload_len > out_cap) {
            return 0;
        }

        push_u32(out, &pos, 0x04034b50U);
        push_u16(out, &pos, 20U);
        push_u16(out, &pos, 0U);
        push_u16(out, &pos, entries[i].method);
        push_u16(out, &pos, 0U);
        push_u16(out, &pos, 0U);
        push_u32(out, &pos, crcs[i]);
        push_u32(out, &pos, comp_sizes[i]);
        push_u32(out, &pos, (uint32_t)entries[i].size);
        push_u16(out, &pos, (uint16_t)name_len);
        push_u16(out, &pos, 0U);
        memcpy(out + pos, entries[i].name, name_len);
        pos += name_len;
        memcpy(out + pos, payload, payload_len);
        pos += payload_len;
    }

    const uint32_t cd_offset = (uint32_t)pos;
    for (size_t i = 0; i < count; ++i) {
        const size_t name_len = strlen(entries[i].name);
        if (pos + 46U + name_len > out_cap) {
            return 0;
        }
        push_u32(out, &pos, 0x02014b50U);
        push_u16(out, &pos, 20U);
        push_u16(out, &pos, 20U);
        push_u16(out, &pos, 0U);
        push_u16(out, &pos, entries[i].method);
        push_u16(out, &pos, 0U);
        push_u16(out, &pos, 0U);
        push_u32(out, &pos, crcs[i]);
        push_u32(out, &pos, comp_sizes[i]);
        push_u32(out, &pos, (uint32_t)entries[i].size);
        push_u16(out, &pos, (uint16_t)name_len);
        push_u16(out, &pos, 0U);
        push_u16(out, &pos, 0U);
        push_u16(out, &pos, 0U);
        push_u16(out, &pos, 0U);
        push_u32(out, &pos, 0U);
        push_u32(out, &pos, offsets[i]);
        memcpy(out + pos, entries[i].name, name_len);
        pos += name_len;
    }

    const uint32_t cd_size = (uint32_t)pos - cd_offset;
    if (pos + 22U > out_cap) {
        return 0;
    }
    push_u32(out, &pos, 0x06054b50U);
    push_u16(out, &pos, 0U);
    push_u16(out, &pos, 0U);
    push_u16(out, &pos, (uint16_t)count);
    push_u16(out, &pos, (uint16_t)count);
    push_u32(out, &pos, cd_size);
    push_u32(out, &pos, cd_offset);
    push_u16(out, &pos, 0U);

    return pos;
}

/** @brief Compara o conteudo de um arquivo pequeno em disco com uma string esperada. */
static int file_equals_string(const char *path, const char *expected)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return 0;
    }
    char buf[512];
    const size_t n = fread(buf, 1, sizeof(buf) - 1U, fp);
    fclose(fp);
    buf[n] = '\0';
    return strcmp(buf, expected) == 0;
}

/** @brief Testa extracao Stored/Deflate, filtro de `.url`/`.jpg`, colisoes `(1)`, CRC-32 e Zip Slip. */
static int test_zip_extraction_and_safety(void)
{
    char ext[16];
    if (!is_allowed_subtitle_extension("movie.SRT", ext) || strcmp(ext, ".srt") != 0) {
        return 0;
    }
    if (is_allowed_subtitle_extension("Shortcut.url", ext)
        || is_allowed_subtitle_extension("poster.jpg", ext)
        || is_allowed_subtitle_extension("../../evil.srt", ext)
        || is_allowed_subtitle_extension("/etc/evil.srt", ext)
        || is_allowed_subtitle_extension("C:\\evil.srt", ext)) {
        return 0;
    }

    char dir_template[] = "/tmp/legendas_test_XXXXXX";
    char *temp_dir = mkdtemp(dir_template);
    if (temp_dir == NULL) {
        perror("mkdtemp");
        return 0;
    }

    const char srt1[] = "1\r\n00:00:01,000 --> 00:00:03,000\r\nVote for Pedro!\r\n";
    const char srt2[] = "1\r\n00:00:02,000 --> 00:00:04,000\r\nGosh!\r\n";
    const char url_junk[] = "[InternetShortcut]\r\nURL=http://example.invalid\r\n";

    const ZipTestEntry entries[] = {
        {"Shortcut.url", (const unsigned char *)url_junk, strlen(url_junk), 0U},
        {"Sample.eng.srt", (const unsigned char *)srt1, strlen(srt1), 8U},
        {"sub/Sample.alt.SRT", (const unsigned char *)srt2, strlen(srt2), 0U}
    };

    unsigned char zip_buf[8192];
    const size_t zip_len = build_test_zip(entries, 3U, zip_buf, sizeof(zip_buf));
    if (zip_len == 0U) {
        rmdir(temp_dir);
        return 0;
    }

    ExtractedFileList list;
    int ok = extract_subtitles_from_zip(zip_buf, zip_len, temp_dir, "Sample", &list) == ZIP_EXTRACT_OK
        && list.extracted_count == 2U
        && list.skipped_count == 1U
        && file_equals_string(list.paths[0], srt1)
        && file_equals_string(list.paths[1], srt2);

    char expected_first[LEGENDAS_MAX_PATH_LEN];
    char expected_second[LEGENDAS_MAX_PATH_LEN];
    (void)snprintf(expected_first, sizeof(expected_first), "%s/Sample.srt", temp_dir);
    (void)snprintf(expected_second, sizeof(expected_second), "%s/Sample(1).srt", temp_dir);
    ok = ok
        && strcmp(list.paths[0], expected_first) == 0
        && strcmp(list.paths[1], expected_second) == 0;

    const unsigned char not_zip[] = "ERROR: not found";
    ok = ok
        && extract_subtitles_from_zip(not_zip, sizeof(not_zip) - 1U, temp_dir, "Sample", &list)
            == ZIP_EXTRACT_NOT_ZIP;

    const ZipTestEntry crc_entry[] = {
        {"check.srt", (const unsigned char *)srt2, strlen(srt2), 0U}
    };
    const size_t crc_zip_len = build_test_zip(crc_entry, 1U, zip_buf, sizeof(zip_buf));
    if (crc_zip_len > 45U) {
        zip_buf[30U + strlen("check.srt")] ^= 0x01U;
        ok = ok
            && extract_subtitles_from_zip(zip_buf, crc_zip_len, temp_dir, "Corrupt", &list)
                == ZIP_EXTRACT_CORRUPT;
    } else {
        ok = 0;
    }

    const ZipTestEntry evil_entry[] = {
        {"../../evil.srt", (const unsigned char *)srt1, strlen(srt1), 0U}
    };
    const size_t evil_zip_len = build_test_zip(evil_entry, 1U, zip_buf, sizeof(zip_buf));
    ok = ok
        && evil_zip_len > 0U
        && extract_subtitles_from_zip(zip_buf, evil_zip_len, temp_dir, "Evil", &list)
            == ZIP_EXTRACT_CORRUPT;

    (void)unlink(expected_first);
    (void)unlink(expected_second);
    (void)rmdir(temp_dir);
    return ok;
}

/** @brief Testa a gravacao segura de legendas planas (nao-ZIP) com allowlist de extensao e colisoes `(1)`. */
static int test_save_plain_subtitle_file(void)
{
    char dir_template[] = "/tmp/legendas_plain_XXXXXX";
    char *temp_dir = mkdtemp(dir_template);
    if (temp_dir == NULL) {
        perror("mkdtemp");
        return 0;
    }

    const char srt_body[] = "1\n00:00:01,000 --> 00:00:02,000\nHello world\n";
    char saved1[LEGENDAS_MAX_PATH_LEN];
    char saved2[LEGENDAS_MAX_PATH_LEN];
    char saved3[LEGENDAS_MAX_PATH_LEN];

    int ok = save_plain_subtitle_file(
                 (const unsigned char *)srt_body,
                 strlen(srt_body),
                 temp_dir,
                 "Film",
                 "movie.release.SRT",
                 saved1) == ZIP_EXTRACT_OK
        && file_equals_string(saved1, srt_body);

    ok = ok
        && save_plain_subtitle_file(
               (const unsigned char *)srt_body,
               strlen(srt_body),
               temp_dir,
               "Film",
               "../../evil.exe",
               saved2) == ZIP_EXTRACT_OK
        && file_equals_string(saved2, srt_body);

    ok = ok
        && save_plain_subtitle_file(
               (const unsigned char *)srt_body,
               strlen(srt_body),
               temp_dir,
               "Film",
               "anime.ASS",
               saved3) == ZIP_EXTRACT_OK
        && file_equals_string(saved3, srt_body);

    char expected1[LEGENDAS_MAX_PATH_LEN];
    char expected2[LEGENDAS_MAX_PATH_LEN];
    char expected3[LEGENDAS_MAX_PATH_LEN];
    (void)snprintf(expected1, sizeof(expected1), "%s/Film.srt", temp_dir);
    (void)snprintf(expected2, sizeof(expected2), "%s/Film(1).srt", temp_dir);
    (void)snprintf(expected3, sizeof(expected3), "%s/Film.ass", temp_dir);

    ok = ok
        && strcmp(saved1, expected1) == 0
        && strcmp(saved2, expected2) == 0
        && strcmp(saved3, expected3) == 0;

    ok = ok
        && save_plain_subtitle_file(
               (const unsigned char *)srt_body,
               0U,
               temp_dir,
               "Film",
               "x.srt",
               saved1) == ZIP_EXTRACT_IO_ERROR;

    (void)unlink(expected1);
    (void)unlink(expected2);
    (void)unlink(expected3);
    (void)rmdir(temp_dir);
    return ok;
}

/** @brief Testa limpeza de nome de video para consulta textual e leitura de config XDG. */
static int test_query_clean_and_config(void)
{
    char q[256];
    if (!clean_video_search_query("(G_P) Berserk 03 (1080p, 10-bit)(8C6A0A1D)", q, sizeof(q))
        || strcmp(q, "Berserk 03") != 0) {
        return 0;
    }
    if (!clean_video_search_query("[SubsPlease] Frieren - 01 (1080p) [ABCDEF12]", q, sizeof(q))
        || strcmp(q, "Frieren - 01") != 0) {
        return 0;
    }
    if (!clean_video_search_query("Eternal.Sunshine.2004.1080p", q, sizeof(q))
        || strcmp(q, "Eternal Sunshine 2004 1080p") != 0) {
        return 0;
    }

    char cfg_template[] = "/tmp/csub_cfg_XXXXXX";
    const int fd = mkstemp(cfg_template);
    if (fd < 0) {
        perror("mkstemp");
        return 0;
    }
    FILE *fp = fdopen(fd, "w");
    if (fp == NULL) {
        close(fd);
        unlink(cfg_template);
        return 0;
    }
    fputs("# Comentario\n"
          "export OPENSUBTITLES_API_KEY=\"os_file_key\"\n"
          "OPENSUBTITLES_TOKEN = 'jwt_tok_123'\n"
          "SUBDL_API_KEY=subdl_file_key\n",
        fp);
    fclose(fp);

    ProviderConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    (void)snprintf(cfg.opensubtitles_api_key, sizeof(cfg.opensubtitles_api_key), "env_wins");

    const int ok = load_provider_config_file(cfg_template, &cfg)
        && strcmp(cfg.opensubtitles_api_key, "env_wins") == 0
        && strcmp(cfg.opensubtitles_token, "jwt_tok_123") == 0
        && strcmp(cfg.subdl_api_key, "subdl_file_key") == 0;

    (void)unlink(cfg_template);
    return ok;
}

/** @brief Testa selecao de provedores, builders HTTPS e parsers JSON do OpenSubtitles REST v1. */
static int test_opensubtitles_provider(void)
{
    SubtitleProvider provider = PROVIDER_SUBDL;
    if (!parse_provider_name("auto", &provider) || provider != PROVIDER_AUTO) {
        return 0;
    }
    if (!parse_provider_name("OpenSubtitles", &provider) || provider != PROVIDER_OPENSUBTITLES) {
        return 0;
    }
    if (!parse_provider_name("os", &provider) || provider != PROVIDER_OPENSUBTITLES) {
        return 0;
    }
    if (!parse_provider_name("subdl", &provider) || provider != PROVIDER_SUBDL) {
        return 0;
    }
    if (!parse_provider_name("sd", &provider) || provider != PROVIDER_SUBDL) {
        return 0;
    }
    if (parse_provider_name("invalid_provider", &provider)) {
        return 0;
    }

    if (strcmp(provider_display_name(PROVIDER_AUTO), "auto") != 0
        || strcmp(provider_display_name(PROVIDER_OPENSUBTITLES), "opensubtitles") != 0
        || strcmp(provider_display_name(PROVIDER_SUBDL), "subdl") != 0) {
        return 0;
    }

    if (strcmp(opensubtitles_language_code(LEGENDAS_LANG_PT_BR), "pt-br") != 0
        || strcmp(opensubtitles_language_code(LEGENDAS_LANG_PT_PT), "pt-pt") != 0
        || strcmp(opensubtitles_language_code(LEGENDAS_LANG_EN), "en") != 0
        || opensubtitles_language_code(999U) != NULL) {
        return 0;
    }

    char url[512];
    char body[256];
    if (!build_opensubtitles_search_url("8E245d9679d31e12", LEGENDAS_LANG_PT_BR, url, sizeof(url))
        || strcmp(
               url,
               "https://api.opensubtitles.com/api/v1/subtitles?languages=pt-br&moviehash=8e245d9679d31e12")
            != 0) {
        return 0;
    }
    if (!build_opensubtitles_query_url("Berserk 03", LEGENDAS_LANG_PT_BR, url, sizeof(url))
        || strcmp(
               url,
               "https://api.opensubtitles.com/api/v1/subtitles?languages=pt-br&query=Berserk%2003")
            != 0) {
        return 0;
    }
    if (build_opensubtitles_search_url("badhash", LEGENDAS_LANG_PT_BR, url, sizeof(url))) {
        return 0;
    }

    if (!build_opensubtitles_download_request("1234567", url, sizeof(url), body, sizeof(body))
        || strcmp(url, "https://api.opensubtitles.com/api/v1/download") != 0
        || strcmp(body, "{\"file_id\":1234567}") != 0) {
        return 0;
    }
    if (build_opensubtitles_download_request("123;drop", url, sizeof(url), body, sizeof(body))
        || build_opensubtitles_download_request("", url, sizeof(url), body, sizeof(body))) {
        return 0;
    }

    const char *search_json =
        "{"
        "  \"total_count\": 2,"
        "  \"data\": ["
        "    {"
        "      \"id\": \"9001\","
        "      \"type\": \"subtitle\","
        "      \"attributes\": {"
        "        \"release\": \"Eternal.Sunshine.2004.1080p.BluRay\","
        "        \"upload_date\": \"2024-06-15T12:34:56Z\","
        "        \"files\": [{\"file_id\": 551122, \"file_name\": \"Eternal.Sunshine.pt-br.srt\"}]"
        "      }"
        "    },"
        "    {"
        "      \"id\": \"9002\","
        "      \"attributes\": {"
        "        \"release\": \"Eternal.Sunshine.Fallback.Release\","
        "        \"upload_date\": \"2023-11-01T00:00:00Z\","
        "        \"files\": [{\"file_id\": 778899, \"file_name\": \"\"}]"
        "      }"
        "    }"
        "  ]"
        "}";

    SubtitleEntry entries[LEGENDAS_TOP10_MAX];
    size_t count = 0;
    if (parse_opensubtitles_search_response(search_json, entries, LEGENDAS_TOP10_MAX, &count) != PARSE_OK
        || count != 2U
        || strcmp(entries[0].id, "551122") != 0
        || strcmp(entries[0].date, "2024-06-15") != 0
        || strcmp(entries[0].name, "Eternal.Sunshine.pt-br.srt") != 0
        || strcmp(entries[1].id, "778899") != 0
        || strcmp(entries[1].date, "2023-11-01") != 0
        || strcmp(entries[1].name, "Eternal.Sunshine.Fallback.Release") != 0) {
        return 0;
    }

    if (parse_opensubtitles_search_response("{\"data\": []}", entries, LEGENDAS_TOP10_MAX, &count)
            != PARSE_NOT_FOUND
        || count != 0U) {
        return 0;
    }
    if (parse_opensubtitles_search_response("   ", entries, LEGENDAS_TOP10_MAX, &count) != PARSE_EMPTY
        || parse_opensubtitles_search_response("<html>error</html>", entries, LEGENDAS_TOP10_MAX, &count)
            != PARSE_UNRECOGNIZED) {
        return 0;
    }

    char dl_link[512];
    char dl_name[256];
    const char *dl_json =
        "{\"link\":\"https:\\/\\/vip.opensubtitles.com\\/download\\/abc\\/sub.srt\","
        "\"file_name\":\"Eternal.Sunshine.pt-br.srt\",\"requests\":1,\"remaining\":19}";
    if (!parse_opensubtitles_download_response(dl_json, dl_link, sizeof(dl_link), dl_name, sizeof(dl_name))
        || strcmp(dl_link, "https://vip.opensubtitles.com/download/abc/sub.srt") != 0
        || strcmp(dl_name, "Eternal.Sunshine.pt-br.srt") != 0) {
        return 0;
    }

    const char *insecure_dl = "{\"link\":\"http://evil.example/sub.srt\",\"file_name\":\"sub.srt\"}";
    if (parse_opensubtitles_download_response(insecure_dl, dl_link, sizeof(dl_link), dl_name, sizeof(dl_name))) {
        return 0;
    }

    return 1;
}

/** @brief Testa builders HTTPS e parser JSON do SubDL REST API v1 (incluindo validacao de URL relativa). */
static int test_subdl_provider(void)
{
    if (strcmp(subdl_language_code(LEGENDAS_LANG_PT_BR), "BR_PT") != 0
        || strcmp(subdl_language_code(LEGENDAS_LANG_PT_PT), "PT") != 0
        || strcmp(subdl_language_code(LEGENDAS_LANG_EN), "EN") != 0
        || subdl_language_code(999U) != NULL) {
        return 0;
    }

    char url[512];
    if (!build_subdl_search_url("key123", "Berserk 03", 0, LEGENDAS_LANG_PT_BR, url, sizeof(url))
        || strcmp(
               url,
               "https://api.subdl.com/api/v1/subtitles?api_key=key123&file_name=Berserk%2003&languages=BR_PT")
            != 0) {
        return 0;
    }
    if (!build_subdl_search_url("key123", "Berserk 03", 1, LEGENDAS_LANG_EN, url, sizeof(url))
        || strcmp(
               url,
               "https://api.subdl.com/api/v1/subtitles?api_key=key123&film_name=Berserk%2003&languages=EN")
            != 0) {
        return 0;
    }

    if (!build_subdl_download_url("/subtitle/3197651-3213944.zip", url, sizeof(url))
        || strcmp(url, "https://dl.subdl.com/subtitle/3197651-3213944.zip") != 0) {
        return 0;
    }

    /* Caminhos relativos perigosos devem ser rejeitados. */
    if (build_subdl_download_url("../evil.zip", url, sizeof(url))
        || build_subdl_download_url("/subtitle/../evil.zip", url, sizeof(url))
        || build_subdl_download_url("https://evil.example/a.zip", url, sizeof(url))
        || build_subdl_download_url("/subtitle/a.zip?x=1", url, sizeof(url))) {
        return 0;
    }

    const char *json =
        "{"
        "  \"status\": true,"
        "  \"subtitles\": ["
        "    {"
        "      \"release_name\": \"Berserk.03.1080p.BluRay\","
        "      \"name\": \"Berserk E03\","
        "      \"url\": \"\\/subtitle\\/3197651-3213944.zip\","
        "      \"date\": \"2024-03-20 10:00:00\""
        "    },"
        "    {"
        "      \"name\": \"Berserk Fallback Name\","
        "      \"url\": \"/subtitle/999-888.zip\""
        "    }"
        "  ]"
        "}";

    SubtitleEntry entries[LEGENDAS_TOP10_MAX];
    size_t count = 0;
    if (parse_subdl_search_response(json, entries, LEGENDAS_TOP10_MAX, &count) != PARSE_OK
        || count != 2U
        || strcmp(entries[0].id, "/subtitle/3197651-3213944.zip") != 0
        || strcmp(entries[0].name, "Berserk.03.1080p.BluRay") != 0
        || strcmp(entries[0].date, "2024-03-20") != 0
        || strcmp(entries[1].id, "/subtitle/999-888.zip") != 0
        || strcmp(entries[1].name, "Berserk Fallback Name") != 0) {
        return 0;
    }

    if (parse_subdl_search_response("{\"status\":true,\"subtitles\":[]}", entries, LEGENDAS_TOP10_MAX, &count)
            != PARSE_NOT_FOUND
        || count != 0U) {
        return 0;
    }
    if (parse_subdl_search_response("", entries, LEGENDAS_TOP10_MAX, &count) != PARSE_EMPTY
        || parse_subdl_search_response("<html>503</html>", entries, LEGENDAS_TOP10_MAX, &count)
            != PARSE_UNRECOGNIZED) {
        return 0;
    }

    return 1;
}

/** @brief Executa todos os testes unitarios do nucleo e retorna `0` se todos passarem. */
int main(void)
{
    if (!test_opensubtitles_hash_small_and_empty()) {
        fprintf(stderr, "Falhou: hash OpenSubtitles em arquivos vazios/pequenos\n");
        return 1;
    }

    if (!test_opensubtitles_hash_large_file()) {
        fprintf(stderr, "Falhou: hash OpenSubtitles em arquivo >= 128 KiB\n");
        return 1;
    }

    if (!test_language_codes()) {
        fprintf(stderr, "Falhou: aliases de idioma (PT-BR, PT-PT/EU, EN)\n");
        return 1;
    }

    if (!test_selection_and_paths()) {
        fprintf(stderr, "Falhou: parsing de selecao e derivacao de caminho\n");
        return 1;
    }

    if (!test_zip_extraction_and_safety()) {
        fprintf(stderr, "Falhou: extracao ZIP, CRC-32 e protecao contra Zip Slip\n");
        return 1;
    }

    if (!test_save_plain_subtitle_file()) {
        fprintf(stderr, "Falhou: gravacao segura de legenda plana (nao-ZIP)\n");
        return 1;
    }

    if (!test_query_clean_and_config()) {
        fprintf(stderr, "Falhou: limpeza de consulta textual e configuracao XDG\n");
        return 1;
    }

    if (!test_opensubtitles_provider()) {
        fprintf(stderr, "Falhou: provedor OpenSubtitles REST API v1\n");
        return 1;
    }

    if (!test_subdl_provider()) {
        fprintf(stderr, "Falhou: provedor SubDL REST API v1\n");
        return 1;
    }

    puts("Todos os testes do core passaram.");
    return 0;
}

/** @} */

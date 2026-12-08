/**
 * @file zip_extract.c
 * @brief Implementacao do extrator ZIP endurecido com `zlib`, CRC-32 e protecao anti-Zip-Slip.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @ingroup csub_zip
 */

#define _POSIX_C_SOURCE 200809L

#include "legendas_zip.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

/** @brief Assinatura do registro End of Central Directory (`PK\x05\x06`). */
#define ZIP_EOCD_SIG 0x06054b50U
/** @brief Assinatura de entrada do Central Directory (`PK\x01\x02`). */
#define ZIP_CD_SIG 0x02014b50U
/** @brief Assinatura de Local File Header (`PK\x03\x04`). */
#define ZIP_LFH_SIG 0x04034b50U

/** @brief Numero maximo de entradas aceitas em um unico arquivo ZIP. */
#define ZIP_MAX_ENTRIES 64U
/** @brief Tamanho maximo descomprimido permitido por legenda individual (16 MiB). */
#define ZIP_MAX_ENTRY_UNCOMPRESSED (16U * 1024U * 1024U)
/** @brief Soma maxima descomprimida permitida por arquivo ZIP (32 MiB). */
#define ZIP_MAX_TOTAL_UNCOMPRESSED (32U * 1024U * 1024U)
/** @brief Limite de tentativas de sufixo `(N)` para evitar sobrescrita de arquivos. */
#define ZIP_MAX_COLLISION_ATTEMPTS 999U

/**
 * @brief Le um inteiro sem sinal de 16 bits little-endian em um buffer.
 *
 * @param[in] buf    Buffer de origem.
 * @param[in] offset Deslocamento inicial em bytes.
 * @return Valor `uint16_t` lido.
 */
static uint16_t read_u16_le(const unsigned char *buf, size_t offset)
{
    return (uint16_t)buf[offset]
        | (uint16_t)((uint16_t)buf[offset + 1U] << 8);
}

/**
 * @brief Le um inteiro sem sinal de 32 bits little-endian em um buffer.
 *
 * @param[in] buf    Buffer de origem.
 * @param[in] offset Deslocamento inicial em bytes.
 * @return Valor `uint32_t` lido.
 */
static uint32_t read_u32_le(const unsigned char *buf, size_t offset)
{
    return (uint32_t)buf[offset]
        | ((uint32_t)buf[offset + 1U] << 8)
        | ((uint32_t)buf[offset + 2U] << 16)
        | ((uint32_t)buf[offset + 3U] << 24);
}

int is_safe_zip_entry_name(const char *entry_name)
{
    if (entry_name == NULL || entry_name[0] == '\0') {
        return 0;
    }

    if (entry_name[0] == '/' || entry_name[0] == '\\') {
        return 0;
    }

    /* Reject Windows drive letters like C:... */
    if (isalpha((unsigned char)entry_name[0]) && entry_name[1] == ':') {
        return 0;
    }

    const char *p = entry_name;
    while (*p != '\0') {
        const unsigned char ch = (unsigned char)*p;
        if (ch < 0x20U || ch == 0x7FU) {
            return 0;
        }
        if (*p == '.' && p[1] == '.') {
            const int start_boundary = (p == entry_name || p[-1] == '/' || p[-1] == '\\');
            const int end_boundary = (p[2] == '\0' || p[2] == '/' || p[2] == '\\');
            if (start_boundary && end_boundary) {
                return 0;
            }
        }
        ++p;
    }

    return 1;
}

int is_allowed_subtitle_extension(const char *entry_name, char ext_output[16])
{
    static const char *const allowed[] = {
        ".srt", ".sub", ".ass", ".ssa", ".vtt", ".smi", ".idx", ".sup"
    };

    if (!is_safe_zip_entry_name(entry_name) || ext_output == NULL) {
        return 0;
    }

    const size_t len = strlen(entry_name);
    if (len == 0 || entry_name[len - 1U] == '/' || entry_name[len - 1U] == '\\') {
        return 0;
    }

    const char *basename = entry_name;
    for (size_t i = 0; i < len; ++i) {
        if (entry_name[i] == '/' || entry_name[i] == '\\') {
            basename = entry_name + i + 1U;
        }
    }

    const char *dot = strrchr(basename, '.');
    if (dot == NULL || dot == basename) {
        return 0;
    }

    const size_t ext_len = strlen(dot);
    if (ext_len == 0 || ext_len >= 16U) {
        return 0;
    }

    char lower_ext[16];
    for (size_t i = 0; i < ext_len; ++i) {
        lower_ext[i] = (char)tolower((unsigned char)dot[i]);
    }
    lower_ext[ext_len] = '\0';

    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (strcmp(lower_ext, allowed[i]) == 0) {
            memcpy(ext_output, lower_ext, ext_len + 1U);
            return 1;
        }
    }

    return 0;
}

/**
 * @brief Localiza o registro *End of Central Directory* (EOCD) varrendo o fim do buffer ZIP.
 *
 * @param[in]  data        Buffer completo do arquivo ZIP.
 * @param[in]  size        Tamanho de `data` em bytes.
 * @param[out] eocd_offset Recebe o deslocamento do EOCD em bytes.
 * @return `1` se um EOCD consistente com o tamanho do buffer for encontrado; `0` caso contrario.
 */
static int find_eocd(const unsigned char *data, size_t size, size_t *eocd_offset)
{
    if (size < 22U) {
        return 0;
    }

    const size_t max_back = (size - 22U > 65535U) ? 65535U : (size - 22U);
    const size_t min_pos = (size - 22U) - max_back;

    for (size_t pos = size - 22U; ; --pos) {
        if (read_u32_le(data, pos) == ZIP_EOCD_SIG) {
            const uint16_t comment_len = read_u16_le(data, pos + 20U);
            if (pos + 22U + (size_t)comment_len == size) {
                *eocd_offset = pos;
                return 1;
            }
        }
        if (pos == min_pos) {
            break;
        }
    }

    return 0;
}

/**
 * @brief Descomprime um fluxo Deflate bruto (metodo 8 do ZIP) usando `zlib` (`-MAX_WBITS`).
 *
 * @param[in]  compressed        Dados comprimidos.
 * @param[in]  compressed_size   Tamanho dos dados comprimidos em bytes.
 * @param[out] uncompressed      Buffer de destino pre-alocado.
 * @param[in]  uncompressed_size Tamanho exato esperado apos a descompressao.
 * @return `ZIP_EXTRACT_OK` se descomprimir exatamente `uncompressed_size` bytes; `ZIP_EXTRACT_CORRUPT` caso contrario.
 */
static ZipExtractStatus inflate_raw_entry(
    const unsigned char *compressed,
    size_t compressed_size,
    unsigned char *uncompressed,
    size_t uncompressed_size)
{
    z_stream zs;
    memset(&zs, 0, sizeof(zs));

    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        return ZIP_EXTRACT_CORRUPT;
    }

    zs.next_in = (Bytef *)(uintptr_t)compressed;
    zs.avail_in = (uInt)compressed_size;
    zs.next_out = uncompressed;
    zs.avail_out = (uInt)uncompressed_size;

    const int rc = inflate(&zs, Z_FINISH);
    const size_t produced = (size_t)zs.total_out;
    inflateEnd(&zs);

    if (rc != Z_STREAM_END || produced != uncompressed_size) {
        return ZIP_EXTRACT_CORRUPT;
    }

    return ZIP_EXTRACT_OK;
}

/**
 * @brief Grava todos os bytes de um buffer em um descritor POSIX, tratando interrupcoes `EINTR`.
 *
 * @param[in] fd     Descritor de arquivo aberto para escrita.
 * @param[in] data   Bytes a gravar.
 * @param[in] length Quantidade total de bytes.
 * @return `1` se todos os bytes foram gravados; `0` em erro de escrita.
 */
static int write_all_fd(int fd, const unsigned char *data, size_t length)
{
    size_t total = 0;
    while (total < length) {
        const ssize_t n = write(fd, data + total, length - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }
        total += (size_t)n;
    }
    return 1;
}

/**
 * @brief Salva uma legenda em disco sem sobrescrever arquivos existentes (`O_CREAT | O_EXCL`).
 *
 * @details
 * Tenta `<output_dir>/<video_stem><extension>` e, em caso de `EEXIST`,
 * incrementa sufixos `(1)`, `(2)`, ..., ate `ZIP_MAX_COLLISION_ATTEMPTS`.
 * Remove o arquivo parcial em caso de falha durante a escrita.
 *
 * @param[in]  output_dir   Diretorio de destino.
 * @param[in]  video_stem   Nome base do video sem extensao.
 * @param[in]  extension    Extensao normalizada da legenda (ex.: `".srt"`).
 * @param[in]  content      Bytes descomprimidos da legenda.
 * @param[in]  content_size Tamanho em bytes de `content`.
 * @param[out] saved_path   Recebe o caminho final efetivamente criado.
 * @return `1` em caso de sucesso; `0` em falha de I/O ou excesso de colisoes.
 */
static int save_unique_subtitle_file(
    const char *output_dir,
    const char *video_stem,
    const char *extension,
    const unsigned char *content,
    size_t content_size,
    char saved_path[LEGENDAS_MAX_PATH_LEN])
{
    for (unsigned int attempt = 0; attempt <= ZIP_MAX_COLLISION_ATTEMPTS; ++attempt) {
        int written;
        if (attempt == 0U) {
            written = snprintf(
                saved_path,
                LEGENDAS_MAX_PATH_LEN,
                "%s/%s%s",
                output_dir,
                video_stem,
                extension);
        } else {
            written = snprintf(
                saved_path,
                LEGENDAS_MAX_PATH_LEN,
                "%s/%s(%u)%s",
                output_dir,
                video_stem,
                attempt,
                extension);
        }

        if (written < 0 || (size_t)written >= LEGENDAS_MAX_PATH_LEN) {
            return 0;
        }

        const int fd = open(saved_path, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0) {
            if (errno == EEXIST) {
                continue;
            }
            return 0;
        }

        const int ok = write_all_fd(fd, content, content_size);
        const int close_rc = close(fd);
        if (!ok || close_rc != 0) {
            (void)unlink(saved_path);
            return 0;
        }

        return 1;
    }

    return 0;
}

ZipExtractStatus extract_subtitles_from_zip(
    const unsigned char *zip_data,
    size_t zip_size,
    const char *output_dir,
    const char *video_stem,
    ExtractedFileList *result)
{
    if (result != NULL) {
        memset(result, 0, sizeof(*result));
    }

    if (zip_data == NULL || output_dir == NULL || output_dir[0] == '\0'
        || video_stem == NULL || video_stem[0] == '\0') {
        return ZIP_EXTRACT_IO_ERROR;
    }

    if (zip_size < 22U || read_u32_le(zip_data, 0) != ZIP_LFH_SIG) {
        return ZIP_EXTRACT_NOT_ZIP;
    }

    size_t eocd_offset = 0;
    if (!find_eocd(zip_data, zip_size, &eocd_offset)) {
        return ZIP_EXTRACT_CORRUPT;
    }

    const uint16_t entry_count = read_u16_le(zip_data, eocd_offset + 10U);
    const uint32_t cd_size = read_u32_le(zip_data, eocd_offset + 12U);
    const uint32_t cd_offset = read_u32_le(zip_data, eocd_offset + 16U);

    if (entry_count > ZIP_MAX_ENTRIES) {
        return ZIP_EXTRACT_LIMIT_EXCEEDED;
    }

    if (cd_offset > zip_size || cd_size > zip_size - cd_offset) {
        return ZIP_EXTRACT_CORRUPT;
    }

    size_t cd_pos = cd_offset;
    const size_t cd_end = (size_t)cd_offset + (size_t)cd_size;
    size_t total_uncompressed = 0;
    size_t extracted_count = 0;
    size_t skipped_count = 0;

    for (uint16_t i = 0; i < entry_count; ++i) {
        if (cd_pos > cd_end || cd_end - cd_pos < 46U) {
            return ZIP_EXTRACT_CORRUPT;
        }
        if (read_u32_le(zip_data, cd_pos) != ZIP_CD_SIG) {
            return ZIP_EXTRACT_CORRUPT;
        }

        const uint16_t flags = read_u16_le(zip_data, cd_pos + 8U);
        const uint16_t method = read_u16_le(zip_data, cd_pos + 10U);
        const uint32_t expected_crc = read_u32_le(zip_data, cd_pos + 16U);
        const uint32_t comp_size = read_u32_le(zip_data, cd_pos + 20U);
        const uint32_t uncomp_size = read_u32_le(zip_data, cd_pos + 24U);
        const uint16_t name_len = read_u16_le(zip_data, cd_pos + 28U);
        const uint16_t extra_len = read_u16_le(zip_data, cd_pos + 30U);
        const uint16_t comment_len = read_u16_le(zip_data, cd_pos + 32U);
        const uint32_t local_offset = read_u32_le(zip_data, cd_pos + 42U);

        const size_t meta_total = 46U + (size_t)name_len + (size_t)extra_len + (size_t)comment_len;
        if (meta_total > cd_end - cd_pos) {
            return ZIP_EXTRACT_CORRUPT;
        }

        if (name_len == 0 || name_len >= 512U) {
            cd_pos += meta_total;
            ++skipped_count;
            continue;
        }

        char entry_name[512];
        memcpy(entry_name, zip_data + cd_pos + 46U, name_len);
        entry_name[name_len] = '\0';
        cd_pos += meta_total;

        /* Reject embedded NUL bytes inside entry name. */
        if (strlen(entry_name) != name_len || !is_safe_zip_entry_name(entry_name)) {
            return ZIP_EXTRACT_CORRUPT;
        }

        char ext[16];
        if (!is_allowed_subtitle_extension(entry_name, ext)) {
            ++skipped_count;
            continue;
        }

        /* Reject encrypted entries. */
        if ((flags & 0x01U) != 0U) {
            return ZIP_EXTRACT_CORRUPT;
        }

        if (uncomp_size > ZIP_MAX_ENTRY_UNCOMPRESSED
            || uncomp_size > ZIP_MAX_TOTAL_UNCOMPRESSED - total_uncompressed
            || extracted_count >= LEGENDAS_MAX_EXTRACTED_FILES) {
            return ZIP_EXTRACT_LIMIT_EXCEEDED;
        }

        if (local_offset > zip_size || zip_size - local_offset < 30U) {
            return ZIP_EXTRACT_CORRUPT;
        }
        if (read_u32_le(zip_data, local_offset) != ZIP_LFH_SIG) {
            return ZIP_EXTRACT_CORRUPT;
        }

        const uint16_t local_name_len = read_u16_le(zip_data, local_offset + 26U);
        const uint16_t local_extra_len = read_u16_le(zip_data, local_offset + 28U);
        const size_t data_offset = (size_t)local_offset + 30U + (size_t)local_name_len + (size_t)local_extra_len;
        if (data_offset > zip_size || comp_size > zip_size - data_offset) {
            return ZIP_EXTRACT_CORRUPT;
        }

        unsigned char *output_buf = malloc(uncomp_size == 0U ? 1U : uncomp_size);
        if (output_buf == NULL) {
            return ZIP_EXTRACT_IO_ERROR;
        }

        ZipExtractStatus decode_status = ZIP_EXTRACT_OK;
        if (method == 0U) {
            if (comp_size != uncomp_size) {
                decode_status = ZIP_EXTRACT_CORRUPT;
            } else if (uncomp_size > 0U) {
                memcpy(output_buf, zip_data + data_offset, uncomp_size);
            }
        } else if (method == 8U) {
            decode_status = inflate_raw_entry(
                zip_data + data_offset,
                comp_size,
                output_buf,
                uncomp_size);
        } else {
            decode_status = ZIP_EXTRACT_CORRUPT;
        }

        if (decode_status != ZIP_EXTRACT_OK) {
            free(output_buf);
            return decode_status;
        }

        const uLong actual_crc = crc32(0L, Z_NULL, 0);
        const uLong computed_crc = crc32(actual_crc, output_buf, (uInt)uncomp_size);
        if ((uint32_t)computed_crc != expected_crc) {
            free(output_buf);
            return ZIP_EXTRACT_CORRUPT;
        }

        char saved_path[LEGENDAS_MAX_PATH_LEN];
        if (!save_unique_subtitle_file(output_dir, video_stem, ext, output_buf, uncomp_size, saved_path)) {
            free(output_buf);
            return ZIP_EXTRACT_IO_ERROR;
        }

        free(output_buf);
        total_uncompressed += uncomp_size;
        if (result != NULL) {
            (void)snprintf(
                result->paths[extracted_count],
                LEGENDAS_MAX_PATH_LEN,
                "%s",
                saved_path);
        }
        ++extracted_count;
    }

    if (result != NULL) {
        result->extracted_count = extracted_count;
        result->skipped_count = skipped_count;
    }

    return extracted_count > 0U ? ZIP_EXTRACT_OK : ZIP_EXTRACT_NO_SUBTITLES;
}

ZipExtractStatus save_plain_subtitle_file(
    const unsigned char *data,
    size_t size,
    const char *output_dir,
    const char *video_stem,
    const char *suggested_filename,
    char saved_path[LEGENDAS_MAX_PATH_LEN])
{
    if (data == NULL
        || size == 0U
        || output_dir == NULL
        || output_dir[0] == '\0'
        || video_stem == NULL
        || video_stem[0] == '\0'
        || saved_path == NULL) {
        return ZIP_EXTRACT_IO_ERROR;
    }

    if (size > ZIP_MAX_ENTRY_UNCOMPRESSED) {
        return ZIP_EXTRACT_LIMIT_EXCEEDED;
    }

    char ext[16];
    if (suggested_filename == NULL
        || !is_allowed_subtitle_extension(suggested_filename, ext)) {
        (void)snprintf(ext, sizeof(ext), ".srt");
    }

    if (!save_unique_subtitle_file(output_dir, video_stem, ext, data, size, saved_path)) {
        return ZIP_EXTRACT_IO_ERROR;
    }

    return ZIP_EXTRACT_OK;
}

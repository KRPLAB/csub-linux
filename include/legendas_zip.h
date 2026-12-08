/**
 * @file legendas_zip.h
 * @brief Interface publica do extrator ZIP seguro para arquivos de legenda.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @details
 * Fornece validacao de nomes de entradas ZIP contra path traversal (*Zip Slip*),
 * filtragem por allowlist de extensoes de legenda e extracao em memoria/disco
 * usando `zlib` com verificacao obrigatoria de CRC-32 e protecao contra
 * sobrescrita de arquivos existentes.
 *
 * @defgroup csub_zip Extracao Segura de ZIP
 * @{
 */

#ifndef LEGENDAS_ZIP_H
#define LEGENDAS_ZIP_H

#include <stddef.h>

/** @brief Numero maximo de arquivos de legenda extraidos em uma unica operacao. */
#define LEGENDAS_MAX_EXTRACTED_FILES 32U

/** @brief Tamanho maximo (incluindo NUL) de um caminho de arquivo salvo. */
#define LEGENDAS_MAX_PATH_LEN 1024U

/**
 * @brief Codigos de retorno da rotina de extracao de legendas de um buffer ZIP.
 */
typedef enum {
    ZIP_EXTRACT_OK,             /**< Pelo menos uma legenda foi verificada e salva com sucesso. */
    ZIP_EXTRACT_NOT_ZIP,        /**< Os dados nao comecam com a assinatura ZIP (`PK\\x03\\x04`). */
    ZIP_EXTRACT_NO_SUBTITLES,   /**< ZIP valido, mas sem nenhuma entrada com extensao de legenda permitida. */
    ZIP_EXTRACT_CORRUPT,        /**< Estrutura ZIP invalida, metodo nao suportado, Zip Slip ou falha de CRC-32. */
    ZIP_EXTRACT_LIMIT_EXCEEDED, /**< Arquivo ultrapassa limites anti-zip-bomb (entradas ou tamanho). */
    ZIP_EXTRACT_IO_ERROR        /**< Falha de alocacao ou erro de escrita no diretorio de destino. */
} ZipExtractStatus;

/**
 * @brief Relatorio dos arquivos salvos e ignorados durante a extracao de um ZIP.
 */
typedef struct {
    char paths[LEGENDAS_MAX_EXTRACTED_FILES][LEGENDAS_MAX_PATH_LEN]; /**< Caminhos completos gravados em disco. */
    size_t extracted_count; /**< Quantidade de arquivos de legenda salvos. */
    size_t skipped_count;   /**< Quantidade de entradas ignoradas (ex.: `.url`, `.jpg`, diretorios). */
} ExtractedFileList;

/**
 * @brief Verifica se o nome de uma entrada ZIP e seguro contra *Zip Slip* e caracteres de controle.
 *
 * @details
 * Rejeita caminhos vazios, caminhos absolutos (`/` ou `\`), prefixos de drive
 * Windows (`C:`), segmentos `..` e caracteres de controle ASCII (`< 0x20` ou `0x7F`).
 *
 * @param[in] entry_name Nome da entrada lido do Central Directory do ZIP.
 * @return `1` se o nome for seguro; `0` caso contrario.
 */
int is_safe_zip_entry_name(const char *entry_name);

/**
 * @brief Verifica se a entrada ZIP possui uma extensao de legenda permitida.
 *
 * @details
 * A allowlist aceita (case-insensitive): `.srt`, `.sub`, `.ass`, `.ssa`,
 * `.vtt`, `.smi`, `.idx` e `.sup`. Diretorios e extensoes como `.url`, `.jpg`
 * ou executaveis sao rejeitados.
 *
 * @param[in]  entry_name Nome da entrada no ZIP.
 * @param[out] ext_output Buffer de 16 bytes que recebe a extensao normalizada em minusculas (ex.: `".srt"`).
 * @return `1` se a entrada for segura e tiver extensao permitida; `0` caso contrario.
 */
int is_allowed_subtitle_extension(const char *entry_name, char ext_output[16]);

/**
 * @brief Extrai e salva legendas de um arquivo ZIP recebido em memoria.
 *
 * @details
 * Le o *End of Central Directory* e percorre o *Central Directory*, valida
 * limites de seguranca e CRC-32 de cada entrada suportada (Stored = 0 e
 * Deflate = 8 via `zlib`) e grava cada legenda atomicamente (`O_CREAT|O_EXCL`)
 * como `<output_dir>/<video_stem><ext>` ou `<output_dir>/<video_stem>(N)<ext>`.
 *
 * @param[in]  zip_data   Buffer contendo os bytes do arquivo `.zip`.
 * @param[in]  zip_size   Tamanho total do buffer `zip_data` em bytes.
 * @param[in]  output_dir Diretorio de destino existente onde os arquivos serao gravados.
 * @param[in]  video_stem Nome base do video (sem extensao) usado na renomeacao das legendas.
 * @param[out] result     Opcional; preenchido com os caminhos salvos e contagens.
 * @return Codigo `ZipExtractStatus` indicando sucesso ou o motivo exato da falha.
 */
ZipExtractStatus extract_subtitles_from_zip(
    const unsigned char *zip_data,
    size_t zip_size,
    const char *output_dir,
    const char *video_stem,
    ExtractedFileList *result);

/**
 * @brief Salva uma legenda recebida diretamente (nao compactada em ZIP) sem sobrescrever existentes.
 *
 * @details
 * Valida a extensao sugerida pela mesma allowlist do extrator ZIP (usando
 * `".srt"` como padrao seguro caso `suggested_filename` nao tenha extensao
 * permitida) e grava atomicamente (`O_CREAT|O_EXCL`) como
 * `<output_dir>/<video_stem><ext>` ou `<output_dir>/<video_stem>(N)<ext>`.
 *
 * @param[in]  data               Bytes da legenda baixada.
 * @param[in]  size               Tamanho em bytes de `data` (deve ser > 0 e <= 16 MiB).
 * @param[in]  output_dir         Diretorio de destino existente.
 * @param[in]  video_stem         Nome base do video sem extensao.
 * @param[in]  suggested_filename Opcional; nome sugerido pelo provedor (usado apenas para detectar extensao).
 * @param[out] saved_path         Recebe o caminho completo do arquivo gravado.
 * @return `ZIP_EXTRACT_OK`, `ZIP_EXTRACT_LIMIT_EXCEEDED` ou `ZIP_EXTRACT_IO_ERROR`.
 */
ZipExtractStatus save_plain_subtitle_file(
    const unsigned char *data,
    size_t size,
    const char *output_dir,
    const char *video_stem,
    const char *suggested_filename,
    char saved_path[LEGENDAS_MAX_PATH_LEN]);

#endif

/** @} */

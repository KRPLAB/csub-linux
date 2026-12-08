/**
 * @file legendas_core.h
 * @brief Interface publica do nucleo do csub-linux (hash 64-bit, idiomas, selecao e caminhos).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @details
 * Este cabecalho declara as funcoes puras em C11 responsaveis por:
 * - calculo do hash de 64 bits no padrao aberto OpenSubtitles/MPC;
 * - resolucao de idiomas suportados (`pt-br`, `pt-pt`/`pt-eu`, `en`);
 * - interpretacao de selecoes de indices (`1`, `1,2`, `all`) e derivacao de caminhos.
 *
 * O modulo nao possui dependencia de rede (`libcurl`), permitindo testes
 * unitarios totalmente offline e deterministas.
 *
 * @defgroup csub_core Nucleo de Hashing e Utilitarios
 * @{
 */

#ifndef LEGENDAS_CORE_H
#define LEGENDAS_CORE_H

#include <stddef.h>
#include <stdio.h>

/** @brief Identificador interno de idioma para Portugues (Brasil). */
#define LEGENDAS_LANG_PT_BR 1U

/** @brief Identificador interno de idioma para Portugues (Portugal). */
#define LEGENDAS_LANG_PT_PT 2U

/** @brief Identificador interno de idioma para Ingles. */
#define LEGENDAS_LANG_EN 3U

/** @brief Quantidade maxima de itens retornados/selecionados no modo Top 10. */
#define LEGENDAS_TOP10_MAX 10U

/**
 * @brief Resultado da analise de uma resposta retornada por um provedor.
 */
typedef enum {
	PARSE_OK,          /**< Resposta valida com pelo menos um resultado util. */
	PARSE_EMPTY,       /**< Corpo vazio ou contendo apenas espacos em branco. */
	PARSE_NOT_FOUND,   /**< Provedor indicou ausencia de legenda compativel. */
	PARSE_UNRECOGNIZED /**< Formato inesperado que nao corresponde ao JSON/XML esperado. */
} ParseStatus;

/**
 * @brief Metadados de uma legenda retornados por um provedor de busca.
 */
typedef struct {
	char id[128];   /**< Identificador da legenda no provedor (`file_id` ou `pid`). */
	char date[128]; /**< Data de publicacao (`YYYY-MM-DD`, quando disponivel). */
	char name[256]; /**< Nome do arquivo ou release da legenda em UTF-8. */
} SubtitleEntry;

/**
 * @brief Calcula o hash OpenSubtitles/MPC de 64 bits a partir de um fluxo posicionavel.
 *
 * @details
 * Soma o tamanho total do arquivo em bytes, os primeiros 64 KiB e os ultimos
 * 64 KiB lidos como blocos `uint64_t` little-endian (modulo 2^64). Para
 * arquivos menores que 64 KiB, soma apenas os blocos completos de 8 bytes do
 * inicio.
 *
 * @param[in,out] input      Fluxo `FILE *` aberto em modo binario e posicionavel (`fseeko`).
 * @param[out]    hex_output Buffer de 17 bytes que recebe o hash em 16 digitos hex minusculos + NUL.
 * @return `1` em caso de sucesso; `0` se ocorrer erro de entrada ou I/O.
 */
int opensubtitles_hash_stream(FILE *input, char hex_output[17]);

/**
 * @brief Calcula o hash OpenSubtitles/MPC de 64 bits de um arquivo no sistema de arquivos.
 *
 * @param[in]  path       Caminho do arquivo de video (suporta arquivos > 4 GiB).
 * @param[out] hex_output Buffer de 17 bytes que recebe o hash hexadecimal + NUL.
 * @return `1` em caso de sucesso; `0` se o arquivo nao puder ser aberto ou lido.
 */
int opensubtitles_hash_file(const char *path, char hex_output[17]);

/**
 * @brief Converte um alias textual de idioma (`pt-br`, `pt-pt`, `en`) para `LEGENDAS_LANG_*`.
 *
 * @details
 * Aceita aliases case-insensitive:
 * - `pt-br`, `pt_br`, `ptbr`, `br` -> `LEGENDAS_LANG_PT_BR`
 * - `pt-pt`, `pt_pt`, `ptpt`, `pt-eu`, `pt_eu`, `pteu`, `pt` -> `LEGENDAS_LANG_PT_PT`
 * - `en`, `eng`, `en-us`, `en_us` -> `LEGENDAS_LANG_EN`
 *
 * @param[in]  value         Texto informado pelo usuario na linha de comando.
 * @param[out] language_code Recebe o identificador resolvido (`LEGENDAS_LANG_*`).
 * @return `1` se o idioma for suportado; `0` caso contrario.
 */
int parse_language_code(const char *value, unsigned int *language_code);

/**
 * @brief Retorna o nome legivel associado a um identificador de idioma.
 *
 * @param[in] language_code Identificador `LEGENDAS_LANG_*`.
 * @return String constante com o nome do idioma (ou `"Desconhecido"`).
 */
const char *language_display_name(unsigned int language_code);

/**
 * @brief Interpreta uma especificacao de indices 1-based (`1`, `1,2`, `all`, `todas`).
 *
 * @details
 * Converte a selecao do usuario para indices 0-based sem duplicatas,
 * validando limites contra `total_count`.
 *
 * @param[in]  spec        String de selecao fornecida pelo usuario.
 * @param[in]  total_count Numero total de legendas disponiveis na lista Top 10.
 * @param[out] out_indices Vetor que recebe os indices 0-based validados.
 * @param[in]  max_indices Capacidade maxima de `out_indices`.
 * @param[out] out_count   Quantidade de indices gravados em `out_indices`.
 * @return `1` se a especificacao for valida; `0` caso contrario.
 */
int parse_selection_indices(
    const char *spec,
    size_t total_count,
    size_t *out_indices,
    size_t max_indices,
    size_t *out_count);

/**
 * @brief Extrai o diretorio pai e o nome base (sem extensao) de um caminho de video.
 *
 * @param[in]  video_path  Caminho absoluto ou relativo do arquivo de video.
 * @param[out] dir_output  Buffer que recebe o diretorio pai (`"."` se nao houver `'/'`).
 * @param[in]  dir_size    Capacidade de `dir_output` em bytes.
 * @param[out] stem_output Buffer que recebe o nome do arquivo sem a extensao final.
 * @param[in]  stem_size   Capacidade de `stem_output` em bytes.
 * @return `1` em caso de sucesso; `0` se o caminho for invalido ou faltar espaco.
 */
int derive_video_dir_and_stem(
    const char *video_path,
    char *dir_output,
    size_t dir_size,
    char *stem_output,
    size_t stem_size);

#endif

/** @} */

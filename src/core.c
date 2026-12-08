/**
 * @file core.c
 * @brief Implementacao do nucleo do csub-linux (hash 64-bit, idiomas, selecao e caminhos).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @ingroup csub_core
 */

#define _POSIX_C_SOURCE 200809L

#include "legendas_core.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

/** @brief Tamanho em bytes dos blocos inicial e final somados no hash OpenSubtitles (64 KiB). */
#define HASH_CHUNK_SIZE 65536U

/**
 * @brief Decodifica 8 bytes consecutivos como um inteiro sem sinal de 64 bits little-endian.
 *
 * @param[in] bytes Ponteiro para pelo menos 8 bytes validos.
 * @return Valor `uint64_t` reconstruido de forma independente da endianness da CPU.
 */
static uint64_t read_le_u64(const unsigned char *bytes) {
	return ((uint64_t)bytes[0]) | ((uint64_t)bytes[1] << 8) |
	       ((uint64_t)bytes[2] << 16) | ((uint64_t)bytes[3] << 24) |
	       ((uint64_t)bytes[4] << 32) | ((uint64_t)bytes[5] << 40) |
	       ((uint64_t)bytes[6] << 48) | ((uint64_t)bytes[7] << 56);
}

/**
 * @brief Soma todos os blocos completos de 8 bytes little-endian presentes em um buffer.
 *
 * @param[in] buffer     Buffer de bytes lidos do arquivo.
 * @param[in] byte_count Numero de bytes validos em `buffer` (bytes excedentes < 8 sao ignorados).
 * @return Soma modulo 2^64 dos blocos de 64 bits.
 */
static uint64_t sum_le_u64_blocks(const unsigned char *buffer,
                                  size_t byte_count) {
	uint64_t sum = 0;
	const size_t block_count = byte_count / 8U;
	for (size_t i = 0; i < block_count; ++i) {
		sum += read_le_u64(buffer + (i * 8U));
	}
	return sum;
}

int opensubtitles_hash_stream(FILE *input, char hex_output[17]) {
	if (input == NULL || hex_output == NULL) {
		return 0;
	}

	if (fseeko(input, 0, SEEK_END) != 0) {
		return 0;
	}

	const off_t file_length = ftello(input);
	if (file_length < 0) {
		return 0;
	}

	if (fseeko(input, 0, SEEK_SET) != 0) {
		return 0;
	}

	const uint64_t file_size = (uint64_t)file_length;
	uint64_t hash = file_size;
	unsigned char buffer[HASH_CHUNK_SIZE];

	const size_t head_read = fread(buffer, 1, HASH_CHUNK_SIZE, input);
	if (ferror(input)) {
		return 0;
	}
	hash += sum_le_u64_blocks(buffer, head_read);

	if (file_size >= HASH_CHUNK_SIZE) {
		if (fseeko(input, file_length - (off_t)HASH_CHUNK_SIZE, SEEK_SET) !=
		    0) {
			return 0;
		}
		const size_t tail_read = fread(buffer, 1, HASH_CHUNK_SIZE, input);
		if (ferror(input) || tail_read != HASH_CHUNK_SIZE) {
			return 0;
		}
		hash += sum_le_u64_blocks(buffer, tail_read);
	}

	const int written = snprintf(hex_output, 17, "%016" PRIx64, hash);
	return written == 16;
}

int opensubtitles_hash_file(const char *path, char hex_output[17]) {
	if (path == NULL || hex_output == NULL) {
		return 0;
	}

	FILE *input = fopen(path, "rb");
	if (input == NULL) {
		return 0;
	}

	const int result = opensubtitles_hash_stream(input, hex_output);
	const int close_result = fclose(input);
	return result && close_result == 0;
}

/**
 * @brief Compara duas strings ASCII ignorando diferencas entre maiusculas e minusculas.
 *
 * @param[in] a Primeira string terminada em NUL.
 * @param[in] b Segunda string terminada em NUL.
 * @return `1` se forem equivalentes; `0` caso contrario.
 */
static int equals_ignore_case(const char *a, const char *b) {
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

int parse_language_code(const char *value, unsigned int *language_code) {
	if (value == NULL || value[0] == '\0' || language_code == NULL) {
		return 0;
	}

	if (equals_ignore_case(value, "pt-br") ||
	    equals_ignore_case(value, "pt_br") ||
	    equals_ignore_case(value, "ptbr") || equals_ignore_case(value, "br")) {
		*language_code = LEGENDAS_LANG_PT_BR;
		return 1;
	}

	if (equals_ignore_case(value, "pt-pt") ||
	    equals_ignore_case(value, "pt_pt") ||
	    equals_ignore_case(value, "ptpt") ||
	    equals_ignore_case(value, "pt-eu") ||
	    equals_ignore_case(value, "pt_eu") ||
	    equals_ignore_case(value, "pteu") || equals_ignore_case(value, "pt")) {
		*language_code = LEGENDAS_LANG_PT_PT;
		return 1;
	}

	if (equals_ignore_case(value, "en") || equals_ignore_case(value, "eng") ||
	    equals_ignore_case(value, "en-us") ||
	    equals_ignore_case(value, "en_us")) {
		*language_code = LEGENDAS_LANG_EN;
		return 1;
	}

	return 0;
}

const char *language_display_name(unsigned int language_code) {
	switch (language_code) {
	case LEGENDAS_LANG_PT_BR:
		return "Portugues (Brasil)";
	case LEGENDAS_LANG_PT_PT:
		return "Portugues (Portugal)";
	case LEGENDAS_LANG_EN:
		return "Ingles";
	default:
		return "Desconhecido";
	}
}

int parse_selection_indices(const char *spec, size_t total_count,
                            size_t *out_indices, size_t max_indices,
                            size_t *out_count) {
	if (spec == NULL || spec[0] == '\0' || total_count == 0 ||
	    out_indices == NULL || max_indices == 0 || out_count == NULL) {
		return 0;
	}

	*out_count = 0;

	if (equals_ignore_case(spec, "all") || equals_ignore_case(spec, "todas")) {
		const size_t limit =
		    total_count < max_indices ? total_count : max_indices;
		for (size_t i = 0; i < limit; ++i) {
			out_indices[i] = i;
		}
		*out_count = limit;
		return 1;
	}

	size_t count = 0;
	const char *cursor = spec;
	while (*cursor != '\0') {
		if (!isdigit((unsigned char)*cursor)) {
			return 0;
		}

		char *end = NULL;
		errno = 0;
		const unsigned long parsed = strtoul(cursor, &end, 10);
		if (errno != 0 || end == cursor || parsed == 0 ||
		    parsed > total_count) {
			return 0;
		}

		const size_t zero_based = (size_t)(parsed - 1UL);
		int duplicate = 0;
		for (size_t i = 0; i < count; ++i) {
			if (out_indices[i] == zero_based) {
				duplicate = 1;
				break;
			}
		}

		if (!duplicate) {
			if (count >= max_indices) {
				return 0;
			}
			out_indices[count++] = zero_based;
		}

		if (*end == ',') {
			cursor = end + 1;
			if (*cursor == '\0') {
				return 0;
			}
		} else if (*end == '\0') {
			cursor = end;
		} else {
			return 0;
		}
	}

	if (count == 0) {
		return 0;
	}

	*out_count = count;
	return 1;
}

int derive_video_dir_and_stem(const char *video_path, char *dir_output,
                              size_t dir_size, char *stem_output,
                              size_t stem_size) {
	if (video_path == NULL || video_path[0] == '\0' || dir_output == NULL ||
	    dir_size == 0 || stem_output == NULL || stem_size == 0) {
		return 0;
	}

	const char *last_slash = strrchr(video_path, '/');
	const char *basename = NULL;

	if (last_slash == NULL) {
		if (snprintf(dir_output, dir_size, ".") >= (int)dir_size) {
			return 0;
		}
		basename = video_path;
	} else if (last_slash == video_path) {
		if (snprintf(dir_output, dir_size, "/") >= (int)dir_size) {
			return 0;
		}
		basename = last_slash + 1;
	} else {
		const size_t dir_len = (size_t)(last_slash - video_path);
		if (dir_len + 1U > dir_size) {
			return 0;
		}
		memcpy(dir_output, video_path, dir_len);
		dir_output[dir_len] = '\0';
		basename = last_slash + 1;
	}

	if (basename[0] == '\0') {
		return 0;
	}

	const char *last_dot = strrchr(basename, '.');
	size_t stem_len = strlen(basename);
	if (last_dot != NULL && last_dot != basename) {
		stem_len = (size_t)(last_dot - basename);
	}

	if (stem_len == 0 || stem_len + 1U > stem_size) {
		return 0;
	}

	memcpy(stem_output, basename, stem_len);
	stem_output[stem_len] = '\0';
	return 1;
}

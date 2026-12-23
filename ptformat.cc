/*
 * libptformat - a library to read ProTools sessions
 *
 * Copyright (C) 2015-2019  Damien Zammit
 * Copyright (C) 2015-2019  Robin Gareus
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <string.h>
#include <assert.h>

#ifdef HAVE_GLIB
# include <glib/gstdio.h>
# define ptf_open	g_fopen
#else
# define ptf_open	fopen
#endif

#include "ptformat/ptformat.h"

#define BITCODE			"0010111100101011"
#define ZMARK			'\x5a'
#define ZERO_TICKS		0xe8d4a51000ULL
#define MAX_CONTENT_TYPE	0x3000
#define MAX_CHANNELS_PER_TRACK	8

#if 0
#define DEBUG
#endif

#ifdef DEBUG
#define verbose_printf(...) printf("XXX PTFORMAT XXX: " __VA_ARGS__)
#else
#define verbose_printf(...)
#endif

using namespace std;

/* Text that isn't UTF-8: Mac Roman in Mac sessions, else Windows-1252 */
static const uint16_t mac_roman[128] = {
	0x00c4, 0x00c5, 0x00c7, 0x00c9, 0x00d1, 0x00d6, 0x00dc, 0x00e1,
	0x00e0, 0x00e2, 0x00e4, 0x00e3, 0x00e5, 0x00e7, 0x00e9, 0x00e8,
	0x00ea, 0x00eb, 0x00ed, 0x00ec, 0x00ee, 0x00ef, 0x00f1, 0x00f3,
	0x00f2, 0x00f4, 0x00f6, 0x00f5, 0x00fa, 0x00f9, 0x00fb, 0x00fc,
	0x2020, 0x00b0, 0x00a2, 0x00a3, 0x00a7, 0x2022, 0x00b6, 0x00df,
	0x00ae, 0x00a9, 0x2122, 0x00b4, 0x00a8, 0x2260, 0x00c6, 0x00d8,
	0x221e, 0x00b1, 0x2264, 0x2265, 0x00a5, 0x00b5, 0x2202, 0x2211,
	0x220f, 0x03c0, 0x222b, 0x00aa, 0x00ba, 0x03a9, 0x00e6, 0x00f8,
	0x00bf, 0x00a1, 0x00ac, 0x221a, 0x0192, 0x2248, 0x2206, 0x00ab,
	0x00bb, 0x2026, 0x00a0, 0x00c0, 0x00c3, 0x00d5, 0x0152, 0x0153,
	0x2013, 0x2014, 0x201c, 0x201d, 0x2018, 0x2019, 0x00f7, 0x25ca,
	0x00ff, 0x0178, 0x2044, 0x20ac, 0x2039, 0x203a, 0xfb01, 0xfb02,
	0x2021, 0x00b7, 0x201a, 0x201e, 0x2030, 0x00c2, 0x00ca, 0x00c1,
	0x00cb, 0x00c8, 0x00cd, 0x00ce, 0x00cf, 0x00cc, 0x00d3, 0x00d4,
	0xf8ff, 0x00d2, 0x00da, 0x00db, 0x00d9, 0x0131, 0x02c6, 0x02dc,
	0x00af, 0x02d8, 0x02d9, 0x02da, 0x00b8, 0x02dd, 0x02db, 0x02c7
};

static const uint16_t cp1252[32] = {
	0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
	0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
	0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
	0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178
};

static bool
valid_utf8(const std::string& s)
{
	for (size_t i = 0; i < s.size();) {
		const uint8_t c = s[i];
		const size_t n = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : 4;
		if (n == 4 || (n && c < 0xc2) || i + n >= s.size())
			return false;
		for (size_t k = 1; k <= n; k++)
			if (((uint8_t)s[i + k] & 0xc0) != 0x80)
				return false;
		i += n + 1;
	}
	return true;
}

static std::string
to_utf8(const std::string& s, bool mac)
{
	if (valid_utf8(s))
		return s;
	std::string out;
	for (size_t i = 0; i < s.size(); i++) {
		const uint8_t c = s[i];
		const uint32_t u = c < 0x80 ? c : mac ? mac_roman[c - 0x80] : c < 0xa0 ? cp1252[c - 0x80] : c;
		if (u < 0x80) {
			out += (char)u;
		} else if (u < 0x800) {
			out += (char)(0xc0 | u >> 6);
			out += (char)(0x80 | (u & 0x3f));
		} else {
			out += (char)(0xe0 | u >> 12);
			out += (char)(0x80 | (u >> 6 & 0x3f));
			out += (char)(0x80 | (u & 0x3f));
		}
	}
	return out;
}

static void
hexdump(uint8_t *data, int length, int level)
{
	int i,j,k,end,step=16;

	for (i = 0; i < length; i += step) {
		end = i + step;
		if (end > length) end = length;
		for (k = 0; k < level; k++)
			printf("    ");
		for (j = i; j < end; j++) {
			printf("%02X ", data[j]);
		}
		for (j = i; j < end; j++) {
			if (data[j] < 128 && data[j] > 32)
				printf("%c", data[j]);
			else
				printf(".");
		}
		printf("\n");
	}
}

PTFFormat::PTFFormat()
	: _ptfunxored(0)
	, _len(0)
	, _sessionrate(0)
	, _version(0)
	, _product(NULL)
	, _targetrate (0)
	, _ratefactor (1.0)
	, is_bigendian(false)
	, _tempos_unread (0)
{
}

PTFFormat::~PTFFormat() {
	cleanup();
}

const std::string
PTFFormat::get_content_description(uint16_t ctype) {
	switch(ctype) {
	case 0x0030:
		return std::string("INFO product and version");
	case 0x1001:
		return std::string("WAV samplerate, size");
	case 0x1003:
		return std::string("WAV metadata");
	case 0x1004:
		return std::string("WAV list full");
	case 0x1007:
		return std::string("region name, number");
	case 0x1008:
		return std::string("AUDIO region name, number (v5)");
	case 0x100b:
		return std::string("AUDIO region list (v5)");
	case 0x100f:
		return std::string("AUDIO region->track entry");
	case 0x1011:
		return std::string("AUDIO region->track map entries");
	case 0x1012:
		return std::string("AUDIO region->track full map");
	case 0x1014:
		return std::string("AUDIO track name, number");
	case 0x1015:
		return std::string("AUDIO tracks");
	case 0x1017:
		return std::string("PLUGIN entry");
	case 0x1018:
		return std::string("PLUGIN full list");
	case 0x1021:
		return std::string("I/O channel entry");
	case 0x1022:
		return std::string("I/O channel list");
	case 0x1028:
		return std::string("INFO sample rate");
	case 0x103a:
		return std::string("WAV names");
	case 0x104f:
		return std::string("AUDIO region->track subentry (v8)");
	case 0x1050:
		return std::string("AUDIO region->track entry (v8)");
	case 0x1052:
		return std::string("AUDIO region->track map entries (v8)");
	case 0x1054:
		return std::string("AUDIO region->track full map (v8)");
	case 0x1056:
		return std::string("MIDI region->track entry");
	case 0x1057:
		return std::string("MIDI region->track map entries");
	case 0x1058:
		return std::string("MIDI region->track full map");
	case 0x2000:
		return std::string("MIDI events block");
	case 0x2001:
		return std::string("MIDI region name, number (v5)");
	case 0x2002:
		return std::string("MIDI regions map (v5)");
	case 0x2030:
		return std::string("MEMORY LOCATION list");
	case 0x2067:
		return std::string("INFO path of session");
	case 0x2077:
		return std::string("MEMORY LOCATION entry");
	case 0x2511:
		return std::string("Snaps block");
	case 0x2519:
		return std::string("MIDI track full list");
	case 0x251a:
		return std::string("MIDI track name, number");
	case 0x2523:
		return std::string("COMPOUND region element");
	case 0x2602:
		return std::string("I/O route");
	case 0x2603:
		return std::string("I/O routing table");
	case 0x2628:
		return std::string("COMPOUND region group");
	case 0x2629:
		return std::string("AUDIO region name, number (v10)");
	case 0x262a:
		return std::string("AUDIO region list (v10)");
	case 0x262c:
		return std::string("COMPOUND region full map");
	case 0x2633:
		return std::string("MIDI regions name, number (v10)");
	case 0x2634:
		return std::string("MIDI regions map (v10)");
	case 0x271a:
		return std::string("MARKER list");
	default:
		return std::string("UNKNOWN content type");
	}
}

static uint16_t
u_endian_read2(unsigned char *buf, bool bigendian)
{
	if (bigendian) {
		return ((uint16_t)(buf[0]) << 8) | (uint16_t)(buf[1]);
	} else {
		return ((uint16_t)(buf[1]) << 8) | (uint16_t)(buf[0]);
	}
}

static uint32_t
u_endian_read3(unsigned char *buf, bool bigendian)
{
	if (bigendian) {
		return ((uint32_t)(buf[0]) << 16) |
			((uint32_t)(buf[1]) << 8) |
			(uint32_t)(buf[2]);
	} else {
		return ((uint32_t)(buf[2]) << 16) |
			((uint32_t)(buf[1]) << 8) |
			(uint32_t)(buf[0]);
	}
}

static uint32_t
u_endian_read4(unsigned char *buf, bool bigendian)
{
	if (bigendian) {
		return ((uint32_t)(buf[0]) << 24) |
			((uint32_t)(buf[1]) << 16) |
			((uint32_t)(buf[2]) << 8) |
			(uint32_t)(buf[3]);
	} else {
		return ((uint32_t)(buf[3]) << 24) |
			((uint32_t)(buf[2]) << 16) |
			((uint32_t)(buf[1]) << 8) |
			(uint32_t)(buf[0]);
	}
}

static uint64_t
u_endian_read5(unsigned char *buf, bool bigendian)
{
	if (bigendian) {
		return ((uint64_t)(buf[0]) << 32) |
			((uint64_t)(buf[1]) << 24) |
			((uint64_t)(buf[2]) << 16) |
			((uint64_t)(buf[3]) << 8) |
			(uint64_t)(buf[4]);
	} else {
		return ((uint64_t)(buf[4]) << 32) |
			((uint64_t)(buf[3]) << 24) |
			((uint64_t)(buf[2]) << 16) |
			((uint64_t)(buf[1]) << 8) |
			(uint64_t)(buf[0]);
	}
}

static uint64_t
u_endian_read8(unsigned char *buf, bool bigendian)
{
	if (bigendian) {
		return ((uint64_t)(buf[0]) << 56) |
			((uint64_t)(buf[1]) << 48) |
			((uint64_t)(buf[2]) << 40) |
			((uint64_t)(buf[3]) << 32) |
			((uint64_t)(buf[4]) << 24) |
			((uint64_t)(buf[5]) << 16) |
			((uint64_t)(buf[6]) << 8) |
			(uint64_t)(buf[7]);
	} else {
		return ((uint64_t)(buf[7]) << 56) |
			((uint64_t)(buf[6]) << 48) |
			((uint64_t)(buf[5]) << 40) |
			((uint64_t)(buf[4]) << 32) |
			((uint64_t)(buf[3]) << 24) |
			((uint64_t)(buf[2]) << 16) |
			((uint64_t)(buf[1]) << 8) |
			(uint64_t)(buf[0]);
	}
}

void
PTFFormat::cleanup(void) {
	_len = 0;
	_sessionrate = 0;
	_version = 0;
	free(_ptfunxored);
	_ptfunxored = NULL;
	free (_product);
	_product = NULL;
	_audiofiles.clear();
	_regions.clear();
	_midiregions.clear();
	_tracks.clear();
	_miditracks.clear();
	_fades.clear();
	_tempos.clear();
	_audio_tracks.clear();
	_tracklist.clear();
	_mixer.clear();
	_plugins.clear();
	_plugin_list.clear();
	_markers.clear();
	_meters.clear();
	_tempos_unread = 0;
	free_all_blocks();
}

int64_t
PTFFormat::foundat(unsigned char *haystack, uint64_t n, const char *needle) {
	int64_t found = 0;
	uint64_t i, j, needle_n;
	needle_n = strlen(needle);

	for (i = 0; i < n; i++) {
		found = i;
		for (j = 0; j < needle_n; j++) {
			if (haystack[i+j] != needle[j]) {
				found = -1;
				break;
			}
		}
		if (found > 0)
			return found;
	}
	return -1;
}

bool
PTFFormat::jumpto(uint32_t *currpos, unsigned char *buf, const uint32_t maxoffset, const unsigned char *needle, const uint32_t needlelen) {
	uint64_t i;
	uint64_t k = *currpos;
	while (k + needlelen < maxoffset) {
		bool foundall = true;
		for (i = 0; i < needlelen; i++) {
			if (buf[k+i] != needle[i]) {
				foundall = false;
				break;
			}
		}
		if (foundall) {
			*currpos = k;
			return true;
		}
		k++;
	}
	return false;
}

bool
PTFFormat::jumpback(uint32_t *currpos, unsigned char *buf, const uint32_t maxoffset, const unsigned char *needle, const uint32_t needlelen) {
	uint64_t i;
	uint64_t k = *currpos;
	while (k > 0 && k + needlelen < maxoffset) {
		bool foundall = true;
		for (i = 0; i < needlelen; i++) {
			if (buf[k+i] != needle[i]) {
				foundall = false;
				break;
			}
		}
		if (foundall) {
			*currpos = k;
			return true;
		}
		k--;
	}
	return false;
}

bool
PTFFormat::foundin(std::string const& haystack, std::string const& needle) {
	size_t found = haystack.find(needle);
	if (found != std::string::npos) {
		return true;
	} else {
		return false;
	}
}

/* Return values:	0            success
			-1           error decrypting pt session
*/
int
PTFFormat::unxor(std::string const& path) {
	FILE *fp;
	unsigned char xxor[256];
	unsigned char ct;
	uint64_t i;
	uint8_t xor_type;
	uint8_t xor_value;
	uint8_t xor_delta;
	uint16_t xor_len;

	if (! (fp = ptf_open(path.c_str(), "rb"))) {
		return -1;
	}

	fseek(fp, 0, SEEK_END);
	_len = ftell(fp);
	if (_len < 0x14) {
		fclose(fp);
		return -1;
	}

	if (! (_ptfunxored = (unsigned char*) malloc(_len * sizeof(unsigned char)))) {
		/* Silently fail -- out of memory*/
		fclose(fp);
		_ptfunxored = 0;
		return -1;
	}

	/* The first 20 bytes are always unencrypted */
	fseek(fp, 0x00, SEEK_SET);
	i = fread(_ptfunxored, 1, 0x14, fp);
	if (i < 0x14) {
		fclose(fp);
		return -1;
	}

	xor_type = _ptfunxored[0x12];
	xor_value = _ptfunxored[0x13];
	xor_len = 256;

	// xor_type 0x01 = ProTools 5, 6, 7, 8 and 9
	// xor_type 0x05 = ProTools 10, 11, 12
	switch(xor_type) {
	case 0x01:
		xor_delta = gen_xor_delta(xor_value, 53, false);
		break;
	case 0x05:
		xor_delta = gen_xor_delta(xor_value, 11, true);
		break;
	default:
		fclose(fp);
		return -1;
	}

	/* Generate the xor_key */
	for (i=0; i < xor_len; i++)
		xxor[i] = (i * xor_delta) & 0xff;

	/* hexdump(xxor, xor_len); */

	/* Read file and decrypt rest of file */
	i = 0x14;
	fseek(fp, i, SEEK_SET);
	while (fread(&ct, 1, 1, fp) != 0) {
		uint8_t xor_index = (xor_type == 0x01) ? i & 0xff : (i >> 12) & 0xff;
		_ptfunxored[i++] = ct ^ xxor[xor_index];
	}
	fclose(fp);
	return 0;
}

/* Return values:	0            success
			-1           error decrypting pt session
			-2           error detecting pt session
			-3           incompatible pt version
			-4           error parsing pt session
*/
int
PTFFormat::load(std::string const& ptf, int64_t targetsr) {
	cleanup();
	_path = ptf;

	if (unxor(_path))
		return -1;

	if (parse_version())
		return -2;

	if (_version < 5 || _version > 12)
		return -3;

	_targetrate = targetsr;

	int err = 0;
	if ((err = parse())) {
		printf ("PARSE FAILED %d\n", err);
		return -4;
	}

	return 0;
}

bool
PTFFormat::parse_version() {
	bool failed = true;
	struct block_t b;

	if (_ptfunxored[0] != '\x03' && foundat(_ptfunxored, 0x100, BITCODE) != 1) {
		return failed;
	}

	is_bigendian = !!_ptfunxored[0x11];

	if (!parse_block_at(0x1f, &b, NULL, 0)) {
		_version = _ptfunxored[0x40];
		if (_version == 0) {
			_version = _ptfunxored[0x3d];
		}
		if (_version == 0) {
			_version = _ptfunxored[0x3a] + 2;
		}
		if (_version != 0)
			failed = false;
		return failed;
	} else {
		if (b.content_type != 0x0003 && b.content_type != 0x2067) {
			uint32_t i = 20;
			while (i < _len) {
				struct block_t c;
				c.block_size = 0;
				if (parse_block_at(i, &c, NULL, 0)) {
					if (c.content_type == 0x0003 || c.content_type == 0x2067) {
						b = c;
						break;
					}
				}
				i += c.block_size ? c.block_size + 7 : 1;
			}
		}
		if (b.content_type == 0x0003) {
			// old
			uint16_t skip = parsestring(b.offset + 3).size() + 8;
			_version = u_endian_read4(&_ptfunxored[b.offset + 3 + skip], is_bigendian);
			failed = false;
		} else if (b.content_type == 0x2067) {
			// new
			_version = 2 + u_endian_read4(&_ptfunxored[b.offset + 20], is_bigendian);
			failed = false;
		}
		return failed;
	}
}

uint8_t
PTFFormat::gen_xor_delta(uint8_t xor_value, uint8_t mul, bool negative) {
	uint16_t i;
	for (i = 0; i < 256; i++) {
		if (((i * mul) & 0xff) == xor_value) {
				return (negative) ? i * (-1) : i;
		}
	}
	// Should not occur
	return 0;
}

void
PTFFormat::setrates(void) {
	_ratefactor = 1.0;
	if (_sessionrate != 0) {
		_ratefactor = (double)_targetrate / _sessionrate;
	}
}

bool
PTFFormat::parse_block_at(uint32_t pos, struct block_t *block, struct block_t *parent, int level) {
	struct block_t b;
	int childjump = 0;
	uint32_t i;
	uint32_t max = _len;

	if (_ptfunxored[pos] != ZMARK)
		return false;

	if (parent)
		max = parent->block_size + parent->offset;

	b.zmark = ZMARK;
	b.block_type = u_endian_read2(&_ptfunxored[pos+1], is_bigendian);
	b.block_size = u_endian_read4(&_ptfunxored[pos+3], is_bigendian);
	b.content_type = u_endian_read2(&_ptfunxored[pos+7], is_bigendian);
	b.offset = pos + 7;

	if (b.block_size + b.offset > max)
		return false;
	if (b.block_type & 0xff00)
		return false;

	block->zmark = b.zmark;
	block->block_type = b.block_type;
	block->block_size = b.block_size;
	block->content_type = b.content_type;
	block->offset = b.offset;
	block->child.clear();

	/* Skip block header and possibly a 4 byte count */
	i = (block->content_type == 0x1004) ? 13 : 1;
	for (; (i < block->block_size) && (pos + i < max); i += childjump ? childjump : 1) {
		int p = pos + i;
		struct block_t bchild;
		childjump = 0;
		if (parse_block_at(p, &bchild, block, level+1)) {
			block->child.push_back(bchild);
			childjump = bchild.block_size + 7;
		}
	}
	return true;
}

void
PTFFormat::dump_block(struct block_t& b, int level)
{
	int i;

	for (i = 0; i < level; i++) {
		printf("    ");
	}
	printf("%s(0x%04x)\n", get_content_description(b.content_type).c_str(), b.content_type);
	hexdump(&_ptfunxored[b.offset], b.block_size, level);

	for (vector<PTFFormat::block_t>::iterator c = b.child.begin();
			c != b.child.end(); ++c) {
		dump_block(*c, level + 1);
	}
}

void
PTFFormat::free_block(struct block_t& b)
{
	for (vector<PTFFormat::block_t>::iterator c = b.child.begin();
			c != b.child.end(); ++c) {
		free_block(*c);
	}

	b.child.clear();
}

void
PTFFormat::free_all_blocks(void)
{
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		free_block(*b);
	}

	blocks.clear();
}

void
PTFFormat::dump(void) {
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		dump_block(*b, 0);
	}
}

void
PTFFormat::parseblocks(void) {
	uint32_t i = 20;

	while (i < _len) {
		struct block_t b;
		if (parse_block_at(i, &b, NULL, 0)) {
			blocks.push_back(b);
		}
		i += b.block_size ? b.block_size + 7 : 1;
	}
}

int
PTFFormat::parse(void) {
	parseblocks();
#ifdef DEBUG
	dump();
#endif
	if (!parseheader())
		return -1;
	setrates();
	if (_sessionrate < 44100 || _sessionrate > 192000)
		return -2;
	if (!parseaudio())
		return -3;
	if (!parserest())
		return -4;
	if (!parsemidi())
		return -5;
	parsefades();
	parsetempo();
	parsetracklist();
	parse_plugin_list();
	parsemixer();
	parsemarkers();
	return 0;
}

bool
PTFFormat::parseheader(void) {
	bool found = false;

	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x1028) {
			_sessionrate = u_endian_read4(&_ptfunxored[b->offset+4], is_bigendian);
			found = true;
		}
	}
	return found;
}

std::string
PTFFormat::parsestring (uint32_t pos) {
	uint32_t length = u_endian_read4(&_ptfunxored[pos], is_bigendian);
	pos += 4;
	return std::string((const char *)&_ptfunxored[pos], length);
}

bool
PTFFormat::parseaudio(void) {
	bool found = false;
	uint32_t nwavs = 0;
	uint32_t n;
	uint32_t pos = 0;
	std::string wavtype;
	std::string wavname;

	// Parse wav names
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x1004) {

			nwavs = u_endian_read4(&_ptfunxored[b->offset+2], is_bigendian);

			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x103a) {
					//nstrings = u_endian_read4(&_ptfunxored[c->offset+1], is_bigendian);
					pos = c->offset + 11;
					// Found wav list
					for (n = 0; (pos < c->offset + c->block_size) && (n < nwavs);) {
						wavname = parsestring(pos);
						pos += wavname.size() + 4;
						wavtype = std::string((const char*)&_ptfunxored[pos], 4);
						pos += 9;
						if (foundin(wavname, std::string(".grp")))
							continue;

						if (foundin(wavname, std::string("Audio Files"))) {
							continue;
						}
						if (foundin(wavname, std::string("Fade Files"))) {
							continue;
						}
						if (_version < 10 && wavtype[0] == '\0') {
							if (!(foundin(wavname, std::string(".wav")) ||
									foundin(wavname, std::string(".aif")) ||
									foundin(wavname, std::string(".sd2")) ||
									foundin(wavname, std::string(".mxf"))) ) {
								continue;
							}
						} else if (_version < 10) {
							if (!(foundin(wavtype, std::string("WAVE")) ||
									foundin(wavtype, std::string("EVAW")) ||
									foundin(wavtype, std::string("AIFF")) ||
									foundin(wavtype, std::string("FFIA")) ||
									foundin(wavtype, std::string("fFXM")) ||
									foundin(wavtype, std::string("MXFf")) ||
									foundin(wavtype, std::string("Sd2f")) ||
									foundin(wavtype, std::string("f2dS"))) ) {
								continue;
							}
						} else {
							if (wavtype[0] != '\0') {
								if (!(foundin(wavtype, std::string("WAVE")) ||
										foundin(wavtype, std::string("EVAW")) ||
										foundin(wavtype, std::string("AIFF")) ||
										foundin(wavtype, std::string("FFIA")) ||
										foundin(wavtype, std::string("fFXM")) ||
										foundin(wavtype, std::string("MXFf"))) ) {
									continue;
								}
							} else if (!(foundin(wavname, std::string(".wav")) ||
									foundin(wavname, std::string(".aif")) ||
									foundin(wavname, std::string(".mxf"))) ) {
								continue;
							}
						}
						found = true;
						wav_t f (n);
						f.filename = wavname;
						n++;
						_audiofiles.push_back(f);
					}
				}
			}
		}
	}

	if (!found) {
		if (nwavs > 0) {
			return false;
		} else {
			return true;
		}
	}

	// Add wav length information
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x1004) {

			vector<PTFFormat::wav_t>::iterator wav = _audiofiles.begin();

			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x1003) {
					for (vector<PTFFormat::block_t>::iterator d = c->child.begin();
							d != c->child.end(); ++d) {
						if (d->content_type == 0x1001 && wav != _audiofiles.end()) {
							(*wav).length = u_endian_read8(&_ptfunxored[d->offset+8], is_bigendian);
							wav++;
						}
					}
				}
			}
		}
	}

	return found;
}


void
PTFFormat::parse_three_point(uint32_t j, uint64_t& start, uint64_t& offset, uint64_t& length) {
	uint8_t offsetbytes, lengthbytes, startbytes;

	if (is_bigendian) {
		offsetbytes = (_ptfunxored[j+4] & 0xf0) >> 4;
		lengthbytes = (_ptfunxored[j+3] & 0xf0) >> 4;
		startbytes = (_ptfunxored[j+2] & 0xf0) >> 4;
		//somethingbytes = (_ptfunxored[j+2] & 0xf);
		//skipbytes = _ptfunxored[j+1];
	} else {
		offsetbytes = (_ptfunxored[j+1] & 0xf0) >> 4; //3
		lengthbytes = (_ptfunxored[j+2] & 0xf0) >> 4;
		startbytes = (_ptfunxored[j+3] & 0xf0) >> 4; //1
		//somethingbytes = (_ptfunxored[j+3] & 0xf);
		//skipbytes = _ptfunxored[j+4];
	}

	switch (offsetbytes) {
	case 5:
		offset = u_endian_read5(&_ptfunxored[j+5], false);
		break;
	case 4:
		offset = (uint64_t)u_endian_read4(&_ptfunxored[j+5], false);
		break;
	case 3:
		offset = (uint64_t)u_endian_read3(&_ptfunxored[j+5], false);
		break;
	case 2:
		offset = (uint64_t)u_endian_read2(&_ptfunxored[j+5], false);
		break;
	case 1:
		offset = (uint64_t)(_ptfunxored[j+5]);
		break;
	default:
		offset = 0;
		break;
	}
	j+=offsetbytes;
	switch (lengthbytes) {
	case 5:
		length = u_endian_read5(&_ptfunxored[j+5], false);
		break;
	case 4:
		length = (uint64_t)u_endian_read4(&_ptfunxored[j+5], false);
		break;
	case 3:
		length = (uint64_t)u_endian_read3(&_ptfunxored[j+5], false);
		break;
	case 2:
		length = (uint64_t)u_endian_read2(&_ptfunxored[j+5], false);
		break;
	case 1:
		length = (uint64_t)(_ptfunxored[j+5]);
		break;
	default:
		length = 0;
		break;
	}
	j+=lengthbytes;
	switch (startbytes) {
	case 5:
		start = u_endian_read5(&_ptfunxored[j+5], false);
		break;
	case 4:
		start = (uint64_t)u_endian_read4(&_ptfunxored[j+5], false);
		break;
	case 3:
		start = (uint64_t)u_endian_read3(&_ptfunxored[j+5], false);
		break;
	case 2:
		start = (uint64_t)u_endian_read2(&_ptfunxored[j+5], false);
		break;
	case 1:
		start = (uint64_t)(_ptfunxored[j+5]);
		break;
	default:
		start = 0;
		break;
	}
}

static uint64_t
le_read_n(const unsigned char *buf, int n) {
	uint64_t v = 0;
	for (int i = n - 1; i >= 0; i--)
		v = (v << 8) | buf[i];
	return v;
}

const PTFFormat::block_t*
PTFFormat::find_block(const std::vector<block_t>& blks, uint16_t ctype) const {
	for (std::vector<block_t>::const_iterator b = blks.begin(); b != blks.end(); ++b)
		if (b->content_type == ctype)
			return &*b;
	return NULL;
}

bool
PTFFormat::parse_fade_entry(uint32_t sizes, uint32_t vals, uint32_t end, uint32_t kindpos, fade_t& f) {
	if (sizes >= _len)
		return false;
	int nx = _ptfunxored[sizes] >> 4;
	int ny = _ptfunxored[sizes] & 0x0f;
	uint32_t kp = kindpos ? kindpos : vals + nx + ny;
	if (nx > 5 || ny > 5 || vals + nx + ny > end || (!kindpos && kp >= end) || kp >= _len)
		return false;
	f.start = (int64_t)le_read_n(&_ptfunxored[vals], nx);
	f.length = (int64_t)le_read_n(&_ptfunxored[vals + nx], ny);
	f.kind = _ptfunxored[kp];
	return true;
}

PTFFormat::fade_shape_t
PTFFormat::parse_fade_shape(uint32_t p, uint32_t end) {
	fade_shape_t s;
	if (p + 3 > end || p + 3 > _len)
		return s;
	s.type = _ptfunxored[p];
	s.preset = (int16_t)u_endian_read2(&_ptfunxored[p + 1], is_bigendian);
	return s;
}

void
PTFFormat::parsefades(void) {
	std::vector<fade_t> list;
	std::vector<bool> valid;
	const block_t *fl;

	if ((fl = find_block(blocks, 0x2630))) {
		for (std::vector<block_t>::const_iterator f = fl->child.begin(); f != fl->child.end(); ++f) {
			if (f->content_type != 0x262f)
				continue;

			fade_t fe;
			uint32_t end = f->offset + f->block_size;
			bool ok = f->block_size >= 12 && parse_fade_entry(f->offset + 7, f->offset + 10, end, 0, fe);
			if (ok) {
				uint32_t kp = f->offset + 10 + (_ptfunxored[f->offset + 7] >> 4) + (_ptfunxored[f->offset + 7] & 0x0f);
				fe.slope = kp + 1 < end ? _ptfunxored[kp + 1] : 0;
				if (fe.kind == 3)
					fe.in = parse_fade_shape(kp + 6, end);
				if (fe.kind == 2)
					fe.out = parse_fade_shape(kp + 12, end);
			}
			list.push_back(fe);
			valid.push_back(ok);
		}
	} else if ((fl = find_block(blocks, 0x100d))) {
		for (std::vector<block_t>::const_iterator f = fl->child.begin(); f != fl->child.end(); ++f) {
			if (f->content_type != 0x100a)
				continue;

			fade_t fe;
			const block_t *k = find_block(f->child, 0x1008);
			const block_t *e = k ? find_block(k->child, 0x1007) : NULL;
			bool ok = e && e->block_size >= 12 &&
				parse_fade_entry(e->offset + (is_bigendian ? 9 : 8), e->offset + 11,
						e->offset + e->block_size, k->offset + k->block_size, fe);
			if (ok) {
				uint32_t kp = k->offset + k->block_size;
				uint32_t end = f->offset + f->block_size;
				fe.slope = kp + 1 < end ? _ptfunxored[kp + 1] : 0;
				fe.out = parse_fade_shape(kp + 18, end);
				fe.in = parse_fade_shape(kp + 43, end);
			}
			list.push_back(fe);
			valid.push_back(ok);
		}
	}

	for (std::vector<block_t>::const_iterator b = blocks.begin(); b != blocks.end(); ++b) {
		uint16_t count = 0;
		if (b->content_type == 0x1054) {
			// PT7 and later: 0x1054 > 0x1052 (one per track) > 0x1050 > 0x104f
			for (std::vector<block_t>::const_iterator c = b->child.begin(); c != b->child.end(); ++c) {
				if (c->content_type != 0x1052)
					continue;
				for (std::vector<block_t>::const_iterator d = c->child.begin(); d != c->child.end(); ++d) {
					const block_t *e = d->content_type == 0x1050 ? find_block(d->child, 0x104f) : NULL;
					if (!e || e->block_size < 14 || e->offset + e->block_size >= _len ||
							_ptfunxored[e->offset + e->block_size] != 0x01)
						continue;
					uint64_t cut = u_endian_read5(&_ptfunxored[e->offset + (is_bigendian ? 12 : 9)], is_bigendian);
					add_fade(list, valid, count, u_endian_read4(&_ptfunxored[e->offset + 4], is_bigendian), cut);
				}
				count++;
			}
			break;
		}
		if (b->content_type == 0x1012) {
			// PT5/6: 0x1012 > 0x1011 (one per track) > 0x100f > 0x100e, the cut is the placement's start
			for (std::vector<block_t>::const_iterator c = b->child.begin(); c != b->child.end(); ++c) {
				if (c->content_type != 0x1011)
					continue;
				for (std::vector<block_t>::const_iterator d = c->child.begin(); d != c->child.end(); ++d) {
					if (d->content_type != 0x100f)
						continue;
					for (std::vector<block_t>::const_iterator e = d->child.begin(); e != d->child.end(); ++e) {
						if (e->content_type != 0x100e || e->block_size < 14 || e->offset + e->block_size >= _len ||
								_ptfunxored[e->offset + e->block_size] != 0x01)
							continue;
						int ns = (u_endian_read4(&_ptfunxored[e->offset + 9], is_bigendian) >> 4) & 0x0f;
						if (ns > 8 || 13u + ns > e->block_size)
							continue;
						uint64_t cut = le_read_n(&_ptfunxored[e->offset + 13], ns);
						add_fade(list, valid, count, u_endian_read4(&_ptfunxored[e->offset + 4], is_bigendian), cut);
					}
				}
				count++;
			}
			break;
		}
	}
}

bool
PTFFormat::text_at(uint32_t p, const char *text) const {
	size_t n = strlen(text);
	return (uint64_t)p + n <= _len && memcmp(&_ptfunxored[p], text, n) == 0;
}

void
PTFFormat::parsetempo(void) {
	bool tempo = false, meter = false;
	for (std::vector<block_t>::const_iterator b = blocks.begin(); b != blocks.end(); ++b) {
		const uint32_t o = b->offset, end = b->offset + b->block_size;
		if (!tempo && b->content_type == 0x2028 && b->block_size >= 41 && text_at(o + 2, "Tempo") &&
				text_at(o + 21, "Const") && text_at(o + 32, "TMS") &&
				u_endian_read4(&_ptfunxored[o + 37], is_bigendian) <= b->block_size &&
				41 + u_endian_read4(&_ptfunxored[o + 37], is_bigendian) + 16 <= b->block_size) {
			tempo = true;
			uint32_t n = u_endian_read4(&_ptfunxored[o + 13], is_bigendian);
			if (n == 0)
				n = 1;
			_tempos_unread = n;
			uint32_t c = o + 21; // "Const"
			for (uint32_t k = 0; k < n; k++) {
				if (c + 20 > end || !text_at(c, "Const") || !text_at(c + 11, "TMS"))
					break;
				const uint32_t at = c + 20 + u_endian_read4(&_ptfunxored[c + 16], is_bigendian);
				if (at < c + 20 || at + 16 > end)
					break;
				tempo_t t;
				uint64_t raw = u_endian_read8(&_ptfunxored[at], is_bigendian);
				memcpy(&t.bpm, &raw, sizeof(t.bpm));
				t.beat = (int64_t)u_endian_read8(&_ptfunxored[at + 8], is_bigendian);
				if (!(t.bpm > 0 && t.bpm < 2000 && t.beat > 0))
					break;
				t.tick = c + 38 <= end ? (int64_t)(u_endian_read8(&_ptfunxored[c + 30], is_bigendian) - ZERO_TICKS) : -1;
				if (k == 0)
					t.tick = 0;
				else if (t.tick <= 0 || (k > 1 && t.tick <= _tempos.back().tick))
					break;
				_tempos.push_back(t);
				_tempos_unread--;
				c = at + 21;
			}
		}
		if (!meter && b->content_type == 0x2029 && b->block_size >= 17 && text_at(o + 2, "Meter")) {
			meter = true;
			const uint32_t n = u_endian_read4(&_ptfunxored[o + 13], is_bigendian);
			for (uint32_t k = 0; k < n && (uint64_t)o + 17 + 36 * (uint64_t)(k + 1) <= _len; k++) {
				const uint32_t p = o + 17 + 36 * k;
				meter_t m;
				m.tick = (int64_t)(u_endian_read8(&_ptfunxored[p], is_bigendian) - ZERO_TICKS);
				m.bar = u_endian_read4(&_ptfunxored[p + 8], is_bigendian);
				m.num = u_endian_read4(&_ptfunxored[p + 12], is_bigendian);
				m.den = u_endian_read4(&_ptfunxored[p + 16], is_bigendian);
				if (m.num == 0 || m.den == 0 || m.tick < 0)
					continue;
				_meters.push_back(m);
			}
		}
	}
}

static std::string
string_at(const unsigned char *buf, uint64_t len, uint32_t p, bool bigendian)
{
	if ((uint64_t)p + 4 > len)
		return std::string();
	uint32_t n = u_endian_read4((unsigned char *)&buf[p], bigendian);
	if ((uint64_t)p + 4 + n > len)
		return std::string();
	return std::string((const char *)&buf[p + 4], n);
}

static int64_t
marker_ticks(uint64_t raw)
{
	raw &= ~(1ULL << 62);
	return raw >= ZERO_TICKS ? (int64_t)(raw - ZERO_TICKS) : 0;
}

void
PTFFormat::parsemarkers(void) {
	for (std::vector<block_t>::const_iterator b = blocks.begin(); b != blocks.end(); ++b) {
		if (b->content_type != 0x2030)
			continue;
		for (std::vector<block_t>::const_iterator c = b->child.begin(); c != b->child.end(); ++c) {
			const uint32_t o = c->offset, end = c->offset + c->block_size;
			if (c->content_type != 0x2077 || c->block_size < 12)
				continue;
			const uint32_t namelen = u_endian_read4(&_ptfunxored[o + 8], is_bigendian);
			const uint64_t p = (uint64_t)o + 12 + namelen;
			if (p + 16 > end)
				continue;
			marker_t m;
			m.number = u_endian_read2(&_ptfunxored[o + 2], is_bigendian);
			const uint32_t flags = u_endian_read4(&_ptfunxored[o + 4], is_bigendian);
			m.kind = (flags >> 8) & 0xff;
			m.absolute = (flags & 0x02) != 0;
			m.name = std::string((const char *)&_ptfunxored[o + 12], namelen);
			const uint64_t start = u_endian_read8(&_ptfunxored[p], is_bigendian);
			const uint64_t stop = u_endian_read8(&_ptfunxored[p + 8], is_bigendian);
			m.start = m.absolute ? (int64_t)(start * _ratefactor) : marker_ticks(start);
			m.end = m.absolute ? (int64_t)(stop * _ratefactor) : marker_ticks(stop);
			m.comment = string_at(_ptfunxored, end, (uint32_t)p + 75, is_bigendian);
			_markers.push_back(m);
		}
		break;
	}
}

const PTFFormat::block_t*
PTFFormat::find_views(const block_t& b) const {
	if (b.content_type == 0x258a && find_block(b.child, 0x2589))
		return &b;
	for (std::vector<block_t>::const_iterator c = b.child.begin(); c != b.child.end(); ++c) {
		const block_t *v = find_views(*c);
		if (v)
			return v;
	}
	return NULL;
}

uint16_t
PTFFormat::strip_color(const block_t& strip) const {
	for (std::vector<block_t>::const_iterator s = strip.child.begin(); s != strip.child.end(); ++s) {
		const block_t *a = find_block(s->child, 0x200a);
		const block_t *c = a ? find_block(a->child, 0x2015) : NULL;
		if (!c || c->child.empty())
			continue;
		const block_t& first = c->child[0];
		const uint64_t end = (uint64_t)c->offset + c->block_size;
		const uint64_t q = (uint64_t)first.offset + first.block_size;
		if (q + 12 > end)
			continue;
		uint64_t p = q + 23 + u_endian_read4(&_ptfunxored[q + 8], is_bigendian);
		for (std::vector<block_t>::const_iterator k = c->child.begin() + 1; k != c->child.end(); ++k)
			if ((uint64_t)k->offset - 7 < p)
				p += k->block_size + 7;
		if (p + 2 <= end)
			return u_endian_read2(&_ptfunxored[p], is_bigendian);
	}
	return COLOR_NONE;
}

PTFFormat::automation_t
PTFFormat::automation(const block_t& b, double scale) const {
	automation_t a;
	const uint64_t end = (uint64_t)b.offset + b.block_size;
	if ((uint64_t)b.offset + 18 > end)
		return a;
	const uint32_t n = u_endian_read4(&_ptfunxored[b.offset + 12], is_bigendian);
	const uint16_t size = u_endian_read2(&_ptfunxored[b.offset + 16], is_bigendian);
	if (size != 2)
		return a;
	for (uint32_t i = 0; i < n; i++) {
		const uint64_t p = (uint64_t)b.offset + 24 + 6 * (uint64_t)i;
		if (p + 6 > end)
			break;
		const uint32_t pos = u_endian_read4(&_ptfunxored[p], is_bigendian);
		const int16_t v = (int16_t)u_endian_read2(&_ptfunxored[p + 4], is_bigendian);
		a.push_back(automation_point_t((uint64_t)(pos * _ratefactor), v * scale));
	}
	return a;
}

PTFFormat::automation_t
PTFFormat::old_automation(const block_t& b, double scale) const {
	automation_t a;
	const uint64_t end = (uint64_t)b.offset + b.block_size;
	if ((uint64_t)b.offset + 6 > end)
		return a;
	const uint32_t n = u_endian_read4(&_ptfunxored[b.offset + 2], is_bigendian);
	uint64_t k = (uint64_t)b.offset + 6;
	while (a.size() < n && k + 18 <= end) {
		const uint32_t run = u_endian_read4(&_ptfunxored[k], is_bigendian);
		const uint64_t pos = u_endian_read8(&_ptfunxored[k + 4], is_bigendian);
		a.push_back(automation_point_t((uint64_t)(pos * _ratefactor), (int32_t)u_endian_read4(&_ptfunxored[k + 14], is_bigendian) * scale));
		k += 18;
		for (uint32_t i = 1; i < run && a.size() < n && k + 6 <= end; i++, k += 6) {
			const uint64_t p = pos + u_endian_read2(&_ptfunxored[k], is_bigendian);
			a.push_back(automation_point_t((uint64_t)(p * _ratefactor), (int32_t)u_endian_read4(&_ptfunxored[k + 2], is_bigendian) * scale));
		}
		if (run == 0)
			break;
	}
	return a;
}

/* Clip gain (0x2637): u32 count, then per gain: 01 46 01 00, u32 size, u16,
*  u32 point count, u16 value size (4), u16, u32 anchor (the clip's offset in its
*  file when the gain was made), then u32 position from the anchor and float dB
*  per point
*/
std::vector<std::pair<uint64_t, PTFFormat::automation_t> >
PTFFormat::clip_gains() const {
	std::vector<std::pair<uint64_t, automation_t> > gains;
	const block_t *b = find_block(blocks, 0x2637);
	if (!b || b->block_size < 6)
		return gains;
	const uint64_t end = (uint64_t)b->offset + b->block_size;
	const uint32_t count = u_endian_read4(&_ptfunxored[b->offset + 2], is_bigendian);
	uint64_t k = (uint64_t)b->offset + 6;
	for (uint32_t i = 0; i < count && k + 22 <= end; i++) {
		const uint64_t next = k + 8 + u_endian_read4(&_ptfunxored[k + 4], is_bigendian);
		const uint32_t n = u_endian_read4(&_ptfunxored[k + 10], is_bigendian);
		automation_t a;
		if (u_endian_read2(&_ptfunxored[k + 14], is_bigendian) == 4) {
			for (uint32_t j = 0; j < n && k + 22 + 8 * (j + 1) <= next && next <= end; j++) {
				const uint64_t q = k + 22 + 8 * j;
				const uint32_t bits = u_endian_read4(&_ptfunxored[q + 4], is_bigendian);
				float db;
				memcpy(&db, &bits, 4);
				a.push_back(automation_point_t((uint64_t)(u_endian_read4(&_ptfunxored[q], is_bigendian) * _ratefactor), db));
			}
		}
		gains.push_back(std::make_pair((uint64_t)u_endian_read4(&_ptfunxored[k + 18], is_bigendian), a));
		k = next;
	}
	return gains;
}

void
PTFFormat::strip_solo(const block_t& strip, mixer_strip_t& m) const {
	const block_t *io = find_block(strip.child, 0x261b);
	const block_t *s = find_block(io ? io->child : strip.child, 0x102d);
	uint64_t p;
	if (s && !s->child.empty() && (p = (uint64_t)s->child[0].offset + s->child[0].block_size) < (uint64_t)s->offset + s->block_size)
		m.solo = _ptfunxored[p] != 0;
	for (std::vector<block_t>::const_iterator c = strip.child.begin(); c != strip.child.end(); ++c) {
		const block_t *a = find_block(c->child, 0x200a);
		if (a && !a->child.empty() && (p = (uint64_t)a->child[0].offset + a->child[0].block_size) < (uint64_t)a->offset + a->block_size) {
			m.solo_safe = _ptfunxored[p] != 0;
			break;
		}
	}
}

void
PTFFormat::parse_plugin_list(void) {
	const block_t *list = find_block(blocks, 0x1018);
	if (!list)
		return;
	for (std::vector<block_t>::const_iterator e = list->child.begin(); e != list->child.end(); ++e) {
		if (e->content_type != 0x1017 || e->block_size < 19 || (uint64_t)e->offset + e->block_size > _len)
			continue;
		const uint32_t n = u_endian_read4(&_ptfunxored[e->offset + 3], is_bigendian);
		if (n > e->block_size - 7 - 12)
			continue;
		const char *name = (const char *)&_ptfunxored[e->offset + 7];
		_plugin_list.push_back(std::make_pair(std::string(name + n, 12), to_utf8(std::string(name, n), is_bigendian)));
	}
}

const PTFFormat::block_t*
PTFFormat::find_nested(const block_t& b, uint16_t ctype) const {
	for (std::vector<block_t>::const_iterator c = b.child.begin(); c != b.child.end(); ++c) {
		if (c->content_type == ctype)
			return &*c;
		const block_t *f = find_nested(*c, ctype);
		if (f)
			return f;
	}
	return NULL;
}

void
PTFFormat::strip_plugins(const block_t& strip, const std::string& name) {
	const block_t *s = find_block(strip.child, 0x261b);
	if (!s)
		s = find_block(strip.child, 0x101c);
	if (!s)
		s = &strip;
	const block_t *slots = find_block(s->child, 0x2627);
	if (!slots)
		slots = find_block(s->child, 0x101a);
	if (!slots)
		return;
	track_plugins_t t;
	t.track = name;
	uint8_t slot = 0;
	for (std::vector<block_t>::const_iterator c = slots->child.begin(); c != slots->child.end(); ++c) {
		const uint16_t ct = c->content_type;
		if (ct != 0x1030 && ct != 0x1031 && ct != 0x1036 && ct != 0x2616 && ct != 0x2617 && ct != 0x2625)
			continue;
		const block_t *st = (ct == 0x1036 || ct == 0x2625) ? NULL : find_nested(*c, 0x1038);
		if (st && st->block_size >= 30 && (uint64_t)st->offset + 30 <= _len) {
			const std::string codes((const char *)&_ptfunxored[st->offset + 18], 12);
			std::string swapped(codes);
			for (int i = 0; i < 12; i += 4)
				std::reverse(swapped.begin() + i, swapped.begin() + i + 4);
			plugin_t p;
			p.slot = slot;
			p.multi_mono = ct == 0x1031 || ct == 0x2617;
			if ((uint64_t)st->offset + st->block_size < _len)
				p.active = _ptfunxored[st->offset + st->block_size] != 0;
			// The list may hold another channel format of it: then match the manufacturer and product only
			for (int len = 12; len >= 8 && p.name.empty(); len -= 4)
				for (std::vector<std::pair<std::string, std::string> >::const_iterator l = _plugin_list.begin(); l != _plugin_list.end(); ++l)
					if (!l->first.compare(0, len, codes, 0, len) || !l->first.compare(0, len, swapped, 0, len)) {
						p.name = l->second;
						break;
					}
			if (p.name.empty())
				p.name = codes.substr(0, 4) + "/" + codes.substr(4, 4) + "/" + codes.substr(8, 4);
			t.plugins.push_back(p);
		}
		slot++;
	}
	if (!t.plugins.empty())
		_plugins.push_back(t);
}

bool
PTFFormat::parse_path(const block_t& io, send_t& s) const {
	bool found = false, surround = false;
	int params = 0;
	for (std::vector<block_t>::const_iterator c = io.child.begin(); c != io.child.end(); ++c) {
		if (c->content_type == 0x1029 && !found && (uint64_t)c->offset + 3 <= _len) {
			s.pre_fader = _ptfunxored[c->offset + 2] == 0; // 1 post-fader
		} else if (c->content_type == 0x260e) {
			if (found)
				break;
			found = true;
			if ((uint64_t)c->offset + 6 <= _len) {
				s.path = u_endian_read2(&_ptfunxored[c->offset + 2], is_bigendian);
				s.active = _ptfunxored[c->offset + 5] != 0;
			}
			if (c->block_size >= 42 && (uint64_t)c->offset + c->block_size <= _len) {
				const uint32_t n = u_endian_read4(&_ptfunxored[c->offset + 38], is_bigendian);
				if (n <= c->block_size - 42)
					s.path_name.assign((const char *)&_ptfunxored[c->offset + 42], n);
			}
		} else if (found && c->content_type == 0x260a && (uint64_t)c->offset + 30 <= _len) {
			int16_t v = (int16_t)u_endian_read2(&_ptfunxored[c->offset + 28], is_bigendian);
			if (params == 0) {
				s.volume = v / 10.0;
				s.volume_automation = automation(*c, 0.1);
			} else if (params == 1) {
				s.mute = v != 0;
				s.mute_automation = automation(*c, 1);
			}
			params++;
		} else if (found && c->content_type == 0x260c) {
			// One channel's panner: a stereo one has a single parameter, the pan
			const block_t *pan = NULL;
			int n = 0;
			for (std::vector<block_t>::const_iterator p = c->child.begin(); p != c->child.end(); ++p)
				if (p->content_type == 0x260a) {
					pan = &*p;
					n++;
				}
			if (n == 1 && (uint64_t)pan->offset + 30 <= _len) {
				s.pans.push_back((int16_t)u_endian_read2(&_ptfunxored[pan->offset + 28], is_bigendian) / 100.0);
				s.pan_automation.push_back(automation(*pan, 0.01));
			}
			else if (n > 1)
				surround = true;
		}
	}
	if (surround) {
		s.pans.clear();
		s.pan_automation.clear();
	}
	return found && params > 0;
}

void
PTFFormat::parsemixer(void) {
	const block_t *mixer = find_block(blocks, 0x2624);
	if (mixer) {
		if (_tracklist.empty() || mixer->child.size() != _tracklist.size())
			return;
		for (size_t i = 0; i < mixer->child.size(); i++) {
			const block_t& e = mixer->child[i];
			mixer_strip_t m;
			m.name = _tracklist[i].name;
			m.color = strip_color(e);
			strip_plugins(e, m.name);
			if (_tracklist[i].type != 5) // a master can't be soloed
				strip_solo(e, m);
			if (e.content_type == 0x2620) {
				const block_t *midi = find_block(e.child, 0x2611);
				const block_t *p = midi ? find_block(midi->child, 0x260a) : NULL;
				if (p && (uint64_t)p->offset + 30 <= _len) {
					m.mute = u_endian_read2(&_ptfunxored[p->offset + 28], is_bigendian) != 0;
					_mixer.push_back(m);
				}
				continue;
			}
			const block_t *strip = find_block(e.child, 0x261b);
			if (!strip)
				continue;
			// The output, then the sends
			bool output = false;
			for (std::vector<block_t>::const_iterator c = strip->child.begin(); c != strip->child.end(); ++c) {
				send_t s;
				if (c->content_type != 0x260d || !parse_path(*c, s)) {
					if (!output && c->content_type == 0x260d)
						break;
					continue;
				}
				if (output) {
					m.sends.push_back(s);
					continue;
				}
				output = true;
				m.output_path = s.path;
				m.output_name = s.path_name;
				m.active = s.active;
				m.volume = s.volume;
				m.mute = s.mute;
				m.pans = s.pans;
				m.volume_automation = s.volume_automation;
				m.mute_automation = s.mute_automation;
				m.pan_automation = s.pan_automation;
			}
			// After the strip's 0x102d: a byte, then the input's path
			const block_t *in = find_block(strip->child, 0x102d);
			const uint64_t p = in ? (uint64_t)in->offset + in->block_size : 0;
			if (in && p + 3 <= (uint64_t)strip->offset + strip->block_size)
				m.input_path = u_endian_read2(&_ptfunxored[p + 1], is_bigendian);
			if (output)
				_mixer.push_back(m);
		}
		return;
	}

	const block_t *old = find_block(blocks, 0x2009);
	if (!old)
		return;

	bool matched = !_tracklist.empty() && old->child.size() == _tracklist.size();
	for (size_t i = 0; matched && i < old->child.size(); i++) {
		const uint16_t ct = old->child[i].content_type;
		const uint16_t type = _tracklist[i].type;
		matched = (ct == 0x101d && type == 0) || (ct == 0x101f && type == 2) || (ct == 0x101e && type == 5) ||
			(ct == 0x200f && type == 1) || (ct == 0x2403 && type == 7);
	}
	if (matched) {
		for (size_t i = 0; i < old->child.size(); i++) {
			const block_t& e = old->child[i];
			mixer_strip_t m;
			m.name = _tracklist[i].name;
			m.color = strip_color(e);
			strip_plugins(e, m.name);
			if (e.content_type == 0x200f) {
				const block_t *b35 = find_block(e.child, 0x2035);
				const block_t *b36 = b35 ? find_block(b35->child, 0x2036) : NULL;
				if (b36 && (uint64_t)b36->offset + 7 <= _len) {
					m.mute = _ptfunxored[b36->offset + 6] != 0;
					_mixer.push_back(m);
				}
				continue;
			}
			if (e.content_type == 0x2403)
				continue;
			// Pans: audio tracks only (the channel count of an aux or master is not known here)
			size_t nch = 0;
			if (e.content_type == 0x101d)
				for (std::vector<audio_track_t>::const_iterator a = _audio_tracks.begin(); a != _audio_tracks.end(); ++a)
					if (a->name == m.name) {
						nch = a->channels.size();
						break;
					}
			if (parse_old_strip(e, nch, m))
				_mixer.push_back(m);
		}
		return;
	}

	// PT5/6: audio strips only
	std::vector<const block_t*> strips;
	for (std::vector<block_t>::const_iterator e = old->child.begin(); e != old->child.end(); ++e)
		if (e->content_type == 0x101d)
			strips.push_back(&*e);
	std::vector<std::string> names;
	std::vector<size_t> nch;
	if (!_tracklist.empty()) {
		for (std::vector<tracklist_entry_t>::const_iterator t = _tracklist.begin(); t != _tracklist.end(); ++t) {
			if (t->type != 0)
				continue;
			size_t n = 0;
			for (std::vector<audio_track_t>::const_iterator a = _audio_tracks.begin(); a != _audio_tracks.end(); ++a)
				if (a->name == t->name) {
					n = a->channels.size();
					break;
				}
			names.push_back(t->name);
			nch.push_back(n);
		}
	} else {
		for (std::vector<audio_track_t>::const_iterator a = _audio_tracks.begin(); a != _audio_tracks.end(); ++a) {
			names.push_back(a->name);
			nch.push_back(a->channels.size());
		}
	}
	if (strips.size() != names.size())
		return;
	for (size_t i = 0; i < strips.size(); i++) {
		mixer_strip_t m;
		m.name = names[i];
		strip_plugins(*strips[i], m.name);
		if (parse_old_strip(*strips[i], nch[i], m))
			_mixer.push_back(m);
	}
}

bool
PTFFormat::parse_old_strip(const block_t& strip, size_t nch, mixer_strip_t& m) {
	const block_t *c1c = find_block(strip.child, 0x101c);
	const block_t *io = c1c ? find_block(c1c->child, 0x1023) : NULL;
	const block_t *p = io ? find_block(io->child, 0x1029) : NULL;
	if (!p || (uint64_t)p->offset + 19 > _len || p->block_size < 19)
		return false;
	m.volume = (int32_t)u_endian_read4(&_ptfunxored[p->offset + 3], is_bigendian) / 10.0;
	m.mute = u_endian_read4(&_ptfunxored[p->offset + 7], is_bigendian) != 0;
	for (size_t c = 0; c < nch && p->block_size >= 19 + 28 * c; c++)
		m.pans.push_back((int32_t)u_endian_read4(&_ptfunxored[p->offset + 15 + 28 * c], is_bigendian) / 100.0);
	// Automation: volume, then mute, in the first two 0x1025; each channel's pan
	// in the first 0x1025 of its 0x1026
	int n1025 = 0, n1026 = 0;
	for (std::vector<block_t>::const_iterator c = io->child.begin(); c != io->child.end(); ++c) {
		if (c->content_type == 0x1025) {
			if (n1025 == 0)
				m.volume_automation = old_automation(*c, 0.1);
			else if (n1025 == 1)
				m.mute_automation = old_automation(*c, 1);
			n1025++;
		} else if (c->content_type == 0x1026) {
			const block_t *pan = find_block(c->child, 0x1025);
			if ((size_t)n1026 < m.pans.size())
				m.pan_automation.push_back(pan ? old_automation(*pan, 0.01) : automation_t());
			if (++n1026 == 2 && (uint64_t)c->offset + c->block_size + 1 <= _len)
				m.active = _ptfunxored[c->offset + c->block_size] != 0;
		}
	}

	uint64_t q = c1c->child.empty() ? 0 : (uint64_t)c1c->child[0].offset + c1c->child[0].block_size;
	if (q && q + 3 <= (uint64_t)c1c->offset + c1c->block_size)
		m.input_path = u_endian_read2(&_ptfunxored[q + 1], is_bigendian);

	bool output = true;
	for (std::vector<block_t>::const_iterator d = c1c->child.begin(); d != c1c->child.end(); ++d) {
		if (d->content_type != 0x1023 || d->child.empty())
			continue;
		q = (uint64_t)d->child[0].offset + d->child[0].block_size;
		const bool used = q + 6 <= (uint64_t)d->offset + d->block_size && u_endian_read4(&_ptfunxored[q], is_bigendian) != 0;
		const uint16_t path = used ? u_endian_read2(&_ptfunxored[q + 4], is_bigendian) : NO_PATH;
		if (output) {
			m.output_path = path;
			output = false;
			continue;
		}
		const block_t *v = find_block(d->child, 0x1029);
		if (!used || !v || v->block_size < 19 || (uint64_t)v->offset + v->block_size > _len)
			continue;
		send_t s;
		s.path = path;
		s.pre_fader = _ptfunxored[v->offset + 2] == 0;
		s.volume = (int32_t)u_endian_read4(&_ptfunxored[v->offset + 3], is_bigendian) / 10.0;
		s.mute = u_endian_read4(&_ptfunxored[v->offset + 7], is_bigendian) != 0;
		for (size_t c = 0; c < nch && v->block_size >= 19 + 28 * c; c++)
			s.pans.push_back((int32_t)u_endian_read4(&_ptfunxored[v->offset + 15 + 28 * c], is_bigendian) / 100.0);
		int n1025 = 0;
		for (std::vector<block_t>::const_iterator a = d->child.begin(); a != d->child.end(); ++a)
			if (a->content_type == 0x1025 && n1025 < 2) {
				if (n1025++ == 0)
					s.volume_automation = old_automation(*a, 0.1);
				else
					s.mute_automation = old_automation(*a, 1);
			} else if (a->content_type == 0x1026 && s.pan_automation.size() < s.pans.size()) {
				const block_t *pan = find_block(a->child, 0x1025);
				s.pan_automation.push_back(pan ? old_automation(*pan, 0.01) : automation_t());
			}
		m.sends.push_back(s);
	}
	const block_t *b0b = find_block(strip.child, 0x200b);
	const block_t *b0a = b0b ? find_block(b0b->child, 0x200a) : NULL;
	const block_t *b15 = b0a ? find_block(b0a->child, 0x2015) : NULL;
	if (b15 && !b15->child.empty()) {
		const block_t& c0 = b15->child.front();
		if ((uint64_t)c0.offset + c0.block_size + 2 <= _len) {
			m.has_view = true;
			m.shown = _ptfunxored[c0.offset + c0.block_size + 1] != 0;
		}
	}
	return true;
}

void
PTFFormat::parsetracklist(void) {
	for (std::vector<block_t>::const_iterator b = blocks.begin(); b != blocks.end(); ++b) {
		if (b->content_type != 0x1015)
			continue;
		for (std::vector<block_t>::const_iterator c = b->child.begin(); c != b->child.end(); ++c) {
			if (c->content_type != 0x1014)
				continue;
			audio_track_t a;
			a.name = string_at(_ptfunxored, _len, c->offset + 2, is_bigendian);
			uint32_t p = c->offset + 2 + 4 + a.name.size() + 1;
			if ((uint64_t)p + 4 > _len)
				continue;
			uint32_t nch = u_endian_read4(&_ptfunxored[p], is_bigendian);
			p += 4;
			if (nch > 64 || (uint64_t)p + 2 * nch > _len)
				continue;
			for (uint32_t k = 0; k < nch; k++)
				a.channels.push_back(u_endian_read2(&_ptfunxored[p + 2 * k], is_bigendian));
			_audio_tracks.push_back(a);
		}
	}

	const block_t *list = find_block(blocks, 0x2519);
	const block_t *mixer = find_block(blocks, 0x2624);
	if (!list)
		return;

	if (!find_block(list->child, 0x251a)) {
		if ((uint64_t)list->offset + 22 > _len)
			return;
		const uint32_t count = u_endian_read4(&_ptfunxored[list->offset + 18], is_bigendian);
		const uint32_t end = list->offset + list->block_size;
		uint32_t p = list->offset + 22;
		std::vector<tracklist_entry_t> flat;
		uint32_t k;
		for (k = 0; k < count; k++) {
			if (p + 6 > end)
				break;
			const uint32_t len = u_endian_read4(&_ptfunxored[p + 2], is_bigendian);
			if (u_endian_read2(&_ptfunxored[p], is_bigendian) > 7 || len > 255 || p + 6 + len + 21 > end)
				break;
			tracklist_entry_t e;
			e.type = u_endian_read2(&_ptfunxored[p], is_bigendian);
			e.name = string_at(_ptfunxored, _len, p + 2, is_bigendian);
			const uint32_t q = p + 6 + len;
			e.has_view = true;
			e.shown = u_endian_read2(&_ptfunxored[q + 18], is_bigendian) != 0;
			flat.push_back(e);
			p = q + 21;
		}
		if (k == count && p == end)
			_tracklist = flat;
		return;
	}

	std::vector<tracklist_entry_t> all;
	for (std::vector<block_t>::const_iterator e = list->child.begin(); e != list->child.end(); ++e) {
		if (e->content_type != 0x251a)
			continue;
		tracklist_entry_t t;
		t.type = u_endian_read2(&_ptfunxored[e->offset + 2], is_bigendian);
		t.name = string_at(_ptfunxored, _len, e->offset + 4, is_bigendian);
		all.push_back(t);
	}

	size_t n = all.size();
	if (mixer && mixer->child.size() <= n)
		n = mixer->child.size();
	else if (n % 2 == 0 && n > 0 && all[0].name == all[n / 2].name)
		n /= 2;
	all.resize(n);

	for (std::vector<block_t>::const_iterator b = blocks.begin(); b != blocks.end(); ++b) {
		const block_t *views = find_views(*b);
		if (!views)
			continue;
		for (std::vector<block_t>::const_iterator v = views->child.begin(); v != views->child.end(); ++v) {
			if (v->content_type != 0x2589 || (uint64_t)v->offset + 8 > _len)
				continue;
			const uint16_t idx = u_endian_read2(&_ptfunxored[v->offset + 2], is_bigendian);
			if (idx >= n)
				continue;
			all[idx].has_view = true;
			all[idx].shown = _ptfunxored[v->offset + 4] != 0;
			all[idx].height = _ptfunxored[v->offset + 6];
		}
		break;
	}
	_tracklist = all;
}

void
PTFFormat::add_fade(const std::vector<fade_t>& list, const std::vector<bool>& valid, uint16_t track, uint32_t index, uint64_t cut) {
	if (index >= list.size() || !valid[index])
		return;
	fade_t f = list[index];
	int64_t x = f.start, y = f.length;
	int64_t pre = y == 0 ? 0 : x;
	f.track = track;
	f.cut = (int64_t)(cut * _ratefactor);
	f.start = (int64_t)(((int64_t)cut - pre) * _ratefactor);
	f.length = (int64_t)((y == 0 ? x : y) * _ratefactor);
	_fades.push_back(f);
}

bool
PTFFormat::parse_placement(uint32_t j, uint32_t end, uint64_t& start, uint64_t& length, uint64_t& hidden) {
	if (j + 4 > end)
		return false;
	uint32_t sizes = u_endian_read4(&_ptfunxored[j], is_bigendian);
	uint8_t fullbytes = (sizes >> 16) & 0xff;
	uint8_t unknownbytes = (sizes >> 8) & 0xf;
	uint8_t lengthbytes = (sizes >> 12) & 0xf;
	uint8_t startbytes = (sizes >> 4) & 0xf;
	if (fullbytes > 8 || lengthbytes > 8 || startbytes > 8)
		return false;
	if (j + 4 + startbytes + unknownbytes + lengthbytes + fullbytes > end)
		return false;

	uint32_t p = j + 4;
	int i;
	start = 0;
	for (i = startbytes - 1; i >= 0; i--)
		start = (start << 8) | _ptfunxored[p + i];
	p += startbytes;
	// The start of the clip that the clip before it, or a crossfade, covers
	hidden = 0;
	for (i = unknownbytes - 1; i >= 0; i--)
		hidden = (hidden << 8) | _ptfunxored[p + i];
	p += unknownbytes;
	length = 0;
	for (i = lengthbytes - 1; i >= 0; i--)
		length = (length << 8) | _ptfunxored[p + i];
	return true;
}

void
PTFFormat::parse_region_info(uint32_t j, block_t& blk, region_t& r) {
	uint64_t findex, start, sampleoffset, length;

	parse_three_point(j, start, sampleoffset, length);

	findex = u_endian_read4(&_ptfunxored[blk.offset + blk.block_size], is_bigendian);
	wav_t f (findex);
	f.posabsolute = start * _ratefactor;
	f.length = length * _ratefactor;

	wav_t found;
	if (find_wav(findex, found)) {
		f.filename = found.filename;
	}

	std::vector<midi_ev_t> m;
	r.startpos = (int64_t)(start*_ratefactor);
	r.sampleoffset = (int64_t)(sampleoffset*_ratefactor);
	r.length = (int64_t)(length*_ratefactor);
	r.wave = f;
	r.midi = m;
}

bool
PTFFormat::parserest(void) {
	uint32_t i, j, count;
	uint64_t start;
	uint16_t rindex, rawindex, tindex, mindex;
	uint32_t nch;
	uint16_t ch_map[MAX_CHANNELS_PER_TRACK];
	bool found = false;
	bool region_is_fade = false;
	std::string regionname, trackname, midiregionname;
	rindex = 0;

	// Parse sources->regions
	const std::vector<std::pair<uint64_t, automation_t> > gains = clip_gains();
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x100b || b->content_type == 0x262a) {
			//nregions = u_endian_read4(&_ptfunxored[b->offset+2], is_bigendian);
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x1008 || c->content_type == 0x2629) {
					vector<PTFFormat::block_t>::iterator d = c->child.begin();
					region_t r;

					found = true;
					j = c->offset + 11;
					regionname = parsestring(j);
					j += regionname.size() + 4;

					r.name = regionname;
					r.index = rindex;
					parse_region_info(j, *d, r);
					// Clip gain: index in 0x2637 at the end of the region's 0x2628, or -1
					if (d->content_type == 0x2628 && d->block_size >= 4) {
						const uint32_t g = u_endian_read4(&_ptfunxored[d->offset + d->block_size - 4], is_bigendian);
						if (g < gains.size()) {
							r.gain = gains[g].second;
							r.gain_anchor = (int64_t)(gains[g].first * _ratefactor);
						}
					}

					_regions.push_back(r);
					rindex++;
				}
			}
			found = true;
		}
	}

	// Parse tracks
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x1015) {
			//ntracks = u_endian_read4(&_ptfunxored[b->offset+2], is_bigendian);
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x1014) {
					j = c->offset + 2;
					trackname = parsestring(j);
					j += trackname.size() + 5;
					nch = u_endian_read4(&_ptfunxored[j], is_bigendian);
					j += 4;
					for (i = 0; i < nch; i++) {
						ch_map[i] = u_endian_read2(&_ptfunxored[j], is_bigendian);

						track_t ti;
						if (!find_track(ch_map[i], ti)) {
							// Add a dummy region for now
							region_t r (65535);
							track_t t (ch_map[i]);
							t.name = trackname;
							t.reg = r;
							_tracks.push_back(t);
						}
						//verbose_printf("%s : %d(%d)\n", reg, nch, ch_map[0]);
						j += 2;
					}
				}
			}
		}
	}

	// MIDI tracks: 0x1058 lists them in the order its placements use
	// (see parsemidi), each 0x1057 starting with the track name.
	bool midi_tracks_listed = false;
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x1058) {
			mindex = 0;
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x1057) {
					// Add a dummy region for now
					region_t r (65535);
					track_t t (mindex++);
					t.name = parsestring(c->offset + 2);
					t.reg = r;
					_miditracks.push_back(t);
				}
			}
			midi_tracks_listed = true;
			break;
		}
	}

	// Otherwise reparse from scratch to exclude audio tracks from all tracks
	// to get midi tracks. 0x2519 lists every track type, so aux, master and
	// instrument tracks can shift the names.
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			!midi_tracks_listed && b != blocks.end(); ++b) {
		if (b->content_type == 0x2519) {
			tindex = 0;
			mindex = 0;
			//ntracks = u_endian_read4(&_ptfunxored[b->offset+2], is_bigendian);
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x251a) {
					j = c->offset + 4;
					trackname = parsestring(j);
					j += trackname.size() + 4 + 18;
					//tindex = u_endian_read4(&_ptfunxored[j], is_bigendian);

					// Add a dummy region for now
					region_t r (65535);
					track_t t (mindex);
					t.name = trackname;
					t.reg = r;

					track_t ti;
					// If the current track is not an audio track, insert as midi track
					if (!(find_track(tindex, ti) && foundin(trackname, ti.name))) {
						_miditracks.push_back(t);
						mindex++;
					}
					tindex++;
				}
			}
		}
	}

	// Parse regions->tracks
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		tindex = 0;
		if (b->content_type == 0x1012) {
			//nregions = u_endian_read4(&_ptfunxored[b->offset+2], is_bigendian);
			count = 0;
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x1011) {
					regionname = parsestring(c->offset + 2);
					for (vector<PTFFormat::block_t>::iterator d = c->child.begin();
							d != c->child.end(); ++d) {
						if (d->content_type == 0x100f) {
							for (vector<PTFFormat::block_t>::iterator e = d->child.begin();
									e != d->child.end(); ++e) {
								if (e->content_type == 0x100e) {
									if (_ptfunxored[e->offset + e->block_size] == 0x01) {
										verbose_printf("dropped fade region\n");
										continue;
									}
									// Region->track
									track_t ti;
									j = e->offset + 4;
									rawindex = u_endian_read4(&_ptfunxored[j], is_bigendian);
									if (!find_track(count, ti))
										continue;
									if (!find_region(rawindex, ti.reg))
										continue;
									uint64_t pos, plen, hidden;
									if (parse_placement(e->offset + 9, e->offset + e->block_size, pos, plen, hidden)) {
										ti.reg.startpos = (int64_t)(pos * _ratefactor);
										if (plen)
											ti.reg.length = (int64_t)(plen * _ratefactor);
										ti.hidden_head = (int64_t)(hidden * _ratefactor);
									}
									if (ti.reg.index != 65535) {
										_tracks.push_back(ti);
									}
								}
							}
						}
					}
					found = true;
					count++;
				}
			}
		} else if (b->content_type == 0x1054) {
			//nregions = u_endian_read4(&_ptfunxored[b->offset+2], is_bigendian);
			count = 0;
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x1052) {
					trackname = parsestring(c->offset + 2);
					uint64_t previous = 0;
					for (vector<PTFFormat::block_t>::iterator d = c->child.begin();
							d != c->child.end(); ++d) {
						if (d->content_type == 0x1050) {
							region_is_fade = false;
							for (vector<PTFFormat::block_t>::iterator e = d->child.begin();
									e != d->child.end(); ++e) {
								if (e->content_type == 0x104f) {
									region_is_fade = (_ptfunxored[e->offset + e->block_size] == 0x01);
									break;
								}
							}
							if (region_is_fade) {
								verbose_printf("dropped fade region\n");
								continue;
							}
							for (vector<PTFFormat::block_t>::iterator e = d->child.begin();
									e != d->child.end(); ++e) {
								if (e->content_type == 0x104f) {
									// Region->track
									j = e->offset + 4;
									rawindex = u_endian_read4(&_ptfunxored[j], is_bigendian);
									j += 4 + 1;
									start = u_endian_read5(&_ptfunxored[is_bigendian ? j + 3 : j], is_bigendian);
									if (start >= ZERO_TICKS) {
										start = start - ZERO_TICKS;
									}
									tindex = count;
									track_t ti;
									if (!find_track(tindex, ti)) {
										verbose_printf("dropped track %d\n", tindex);
										continue;
									}
									if (!find_region(rawindex, ti.reg)) {
										verbose_printf("dropped region %d\n", rawindex);
										continue;
									}
									if (start < previous) {
										const int64_t head = (int64_t)((previous - start) * _ratefactor);
										if (head < ti.reg.length) {
											ti.reg.sampleoffset += head;
											ti.reg.length -= head;
											start = previous;
										}
									}
									previous = start;
									ti.reg.startpos = start * _ratefactor;
									if (e->block_size > 17) {
										ti.muted = (_ptfunxored[e->offset + 2] == 0x01);
										ti.overlap = _ptfunxored[e->offset + 17];
									}
									if (e->block_size > 19)
										ti.color = u_endian_read2(&_ptfunxored[e->offset + 18], is_bigendian);
									if (ti.reg.index != 65535) {
										_tracks.push_back(ti);
									}
								}
							}
						}
					}
					found = true;
					count++;
				}
			}
		}
	}
	for (std::vector<track_t>::iterator tr = _tracks.begin();
			tr != _tracks.end(); /* noop */) {
		if ((*tr).reg.index == 65535) {
			tr = _tracks.erase(tr);
		} else {
			tr++;
		}
	}

	if (_tracks.begin() == _tracks.end())
		return found;

	/* Sort track entries by index */
	std::stable_sort(_tracks.begin(), _tracks.end());

	/* Renumber track entries to be gapless */
	for (std::vector<track_t>::iterator tr = _tracks.begin() + 1;
			tr != _tracks.end(); tr++) {
		while ((*tr).index == (*(tr-1)).index) {
			tr++;
			if (tr == _tracks.end()) {
				break;
			}
		}
		if (tr == _tracks.end()) {
			break;
		}
		int diffn = (*tr).index - (*(tr-1)).index - 1;
		if (diffn) {
			for (std::vector<track_t>::iterator rest = tr;
					rest != _tracks.end(); rest++) {
				(*rest).index -= diffn;
			}
		}
	}

	/* Renumber track entries to be zero based */
	int first = _tracks[0].index;
	if (first > 0) {
		for (std::vector<track_t>::iterator tr = _tracks.begin();
				tr != _tracks.end(); tr++) {
			(*tr).index -= first;
		}
	}
	return found;
}

struct mchunk {
	mchunk (uint64_t zt, uint64_t ml, std::vector<PTFFormat::midi_ev_t> const& c)
	: zero (zt)
	, maxlen (ml)
	, chunk (c)
	{}
	uint64_t zero;
	uint64_t maxlen;
	std::vector<PTFFormat::midi_ev_t> chunk;
	std::vector<PTFFormat::midi_cc_t> cc; // pos: absolute ticks
};

static void
midi_controllers(unsigned char *buf, uint32_t k, uint32_t end, bool bigendian, std::vector<PTFFormat::midi_cc_t>& out)
{
	// One MdCDS per kind of data, up to the next chunk's MdNLB
	for (;;) {
		for (; k + 11 <= end; k++)
			if (!memcmp(&buf[k], "MdNLB", 5))
				return;
			else if (!memcmp(&buf[k], "MdCDS", 5))
				break;
		if (k + 11 > end)
			return;
		const uint32_t stop = std::min<uint64_t>(end, (uint64_t)k + 11 + u_endian_read4(&buf[k + 7], bigendian));
		int type = -1, controller = 0;
		for (k += 11; k + 10 <= stop; ) {
			const uint32_t size = u_endian_read4(&buf[k + 6], bigendian);
			const uint32_t p = k + 10;
			if ((uint64_t)p + size > stop)
				return;
			if (!memcmp(&buf[k], "Mdss", 4) && size >= 2) {
				type = buf[p];
				controller = buf[p + 1];
			} else if (!memcmp(&buf[k], "MdCD", 4) && size >= 4) {
				const uint32_t n = u_endian_read4(&buf[p], bigendian);
				for (uint32_t i = 0; type >= 1 && type <= 4 && i < n && p + 4 + 12 * (i + 1) <= p + size; i++) {
					PTFFormat::midi_cc_t c;
					c.pos = u_endian_read5(&buf[p + 4 + 12 * i], bigendian);
					c.type = type;
					c.controller = type == 2 ? controller : 0;
					c.value = type == 1 ? (int32_t)u_endian_read4(&buf[p + 4 + 12 * i + 8], bigendian) : buf[p + 4 + 12 * i + 8];
					out.push_back(c);
				}
			} else {
				return;
			}
			k = p + size;
		}
		k = stop;
	}
}

bool
PTFFormat::parsemidi(void) {
	uint32_t i, j, k, n, rindex, tindex, count, rawindex;
	uint64_t n_midi_events, zero_ticks, start, offset, length, start2, stop2;
	uint64_t midi_pos, midi_len, max_pos, region_pos;
	uint8_t midi_velocity, midi_note;
	uint16_t regionnumber = 0;
	std::string midiregionname;

	std::vector<mchunk> midichunks;
	midi_ev_t m;

	std::string regionname, trackname;
	rindex = 0;

	// Parse MIDI events
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x2000) {

			k = b->offset;

			// Parse all midi chunks, not 1:1 mapping to regions yet
			while (k + 35 < b->block_size + b->offset) {
				max_pos = 0;
				std::vector<midi_ev_t> midi;

				if (!jumpto(&k, _ptfunxored, _len, (const unsigned char *)"MdNLB", 5)) {
					break;
				}
				k += 11;
				n_midi_events = u_endian_read4(&_ptfunxored[k], is_bigendian);

				k += 4;
				zero_ticks = u_endian_read5(&_ptfunxored[k], is_bigendian);
				for (i = 0; i < n_midi_events && k < _len; i++, k += 35) {
					midi_pos = u_endian_read5(&_ptfunxored[k], is_bigendian);
					midi_pos -= zero_ticks;
					midi_note = _ptfunxored[k+8];
					midi_len = u_endian_read5(&_ptfunxored[k+9], is_bigendian);
					midi_velocity = _ptfunxored[k+17];

					if (midi_pos + midi_len > max_pos) {
						max_pos = midi_pos + midi_len;
					}

					m.pos = midi_pos;
					m.length = midi_len;
					m.note = midi_note;
					m.velocity = midi_velocity;
					midi.push_back(m);
				}
				midichunks.push_back(mchunk (zero_ticks, max_pos, midi));
				midi_controllers(_ptfunxored, k, b->offset + b->block_size, is_bigendian, midichunks.back().cc);
			}

		// Put chunks onto regions
		} else if ((b->content_type == 0x2002) || (b->content_type == 0x2634)) {
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if ((c->content_type == 0x2001) || (c->content_type == 0x2633)) {
					for (vector<PTFFormat::block_t>::iterator d = c->child.begin();
							d != c->child.end(); ++d) {
						if ((d->content_type == 0x1007) || (d->content_type == 0x2628)) {
							j = d->offset + 2;
							midiregionname = parsestring(j);
							j += 4 + midiregionname.size();
							parse_three_point(j, region_pos, zero_ticks, midi_len);
							j = d->offset + d->block_size;
							rindex = u_endian_read4(&_ptfunxored[j], is_bigendian);
							region_t r (regionnumber++);
							r.name = midiregionname;
							r.startpos = (int64_t)0xe8d4a51000ULL;
							r.sampleoffset = 0;
							r.length = 0;
							if (rindex < midichunks.size()) {
								struct mchunk mc = *(midichunks.begin()+rindex);
								const uint64_t from = midi_len == 0 ? mc.zero : zero_ticks;
								for (std::vector<midi_cc_t>::const_iterator c = mc.cc.begin(); c != mc.cc.end(); ++c) {
									const int64_t at = (int64_t)c->pos - (int64_t)from;
									if (at < 0 || (midi_len != 0 && at >= (int64_t)midi_len))
										continue;
									midi_cc_t e = *c;
									e.pos = at;
									r.midi_cc.push_back(e);
								}
								if (midi_len == 0) {
									r.length = mc.maxlen;
									r.midi = mc.chunk;
								} else {
									r.length = midi_len;
									for (std::vector<midi_ev_t>::const_iterator ev = mc.chunk.begin();
											ev != mc.chunk.end(); ++ev) {
										int64_t at = (int64_t)(mc.zero + ev->pos) - (int64_t)zero_ticks;
										if (at < 0 || at >= (int64_t)midi_len)
											continue;
										midi_ev_t e = *ev;
										e.pos = at;
										r.midi.push_back(e);
									}
								}
							}

							_midiregions.push_back(r);
							//verbose_printf("MIDI %s : r(%d) (%llu, %llu, %llu)\n", str, rindex, zero_ticks, region_pos, midi_len);
							//dump_block(*d, 1);
						}
					}
				}
			}
		} 
	}
	
	// COMPOUND MIDI regions
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x262c) {
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x262b) {
					for (vector<PTFFormat::block_t>::iterator d = c->child.begin();
							d != c->child.end(); ++d) {
						if (d->content_type == 0x2628) {
							count = 0;
							j = d->offset + 2;
							regionname = parsestring(j);
							j += 4 + regionname.size();
							parse_three_point(j, start, offset, length);
							j = d->offset + d->block_size + 2;
							n = u_endian_read2(&_ptfunxored[j], is_bigendian);

							for (vector<PTFFormat::block_t>::iterator e = d->child.begin();
									e != d->child.end(); ++e) {
								if (e->content_type == 0x2523) {
									// FIXME Compound MIDI region
									j = e->offset + 39;
									rawindex = u_endian_read4(&_ptfunxored[j], is_bigendian);
									j += 12; 
									start2 = u_endian_read5(&_ptfunxored[j], is_bigendian);
									int64_t signedval = (int64_t)start2;
									signedval -= ZERO_TICKS;
									if (signedval < 0) {
										signedval = -signedval;
									}
									start2 = signedval;
									j += 8;
									stop2 = u_endian_read5(&_ptfunxored[j], is_bigendian);
									signedval = (int64_t)stop2;
									signedval -= ZERO_TICKS;
									if (signedval < 0) {
										signedval = -signedval;
									}
									stop2 = signedval;
									j += 16;
									//nn = u_endian_read4(&_ptfunxored[j], is_bigendian);
									count++;
								}
							}
							if (!count) {
								// Plain MIDI region
								struct mchunk mc = *(midichunks.begin()+n);

								region_t r (n);
								r.name = midiregionname;
								r.startpos = (int64_t)0xe8d4a51000ULL;
								r.length = mc.maxlen;
								r.midi = mc.chunk;
								_midiregions.push_back(r);
							}
						}
					}
				}
			}
		} 
	}
	
	// Put midi regions onto midi tracks
	for (vector<PTFFormat::block_t>::iterator b = blocks.begin();
			b != blocks.end(); ++b) {
		if (b->content_type == 0x1058) {
			//nregions = u_endian_read4(&_ptfunxored[b->offset+2], is_bigendian);
			count = 0;
			for (vector<PTFFormat::block_t>::iterator c = b->child.begin();
					c != b->child.end(); ++c) {
				if (c->content_type == 0x1057) {
					regionname = parsestring(c->offset + 2);
					for (vector<PTFFormat::block_t>::iterator d = c->child.begin();
							d != c->child.end(); ++d) {
						if (d->content_type == 0x1056) {
							for (vector<PTFFormat::block_t>::iterator e = d->child.begin();
									e != d->child.end(); ++e) {
								if (e->content_type == 0x104f) {
									// MIDI region->MIDI track
									track_t ti;
									j = e->offset + 4;
									rawindex = u_endian_read4(&_ptfunxored[j], is_bigendian);
									j += 4 + 1;
									start = u_endian_read5(&_ptfunxored[j], is_bigendian);
									tindex = count;
									if (!find_miditrack(tindex, ti)) {
										verbose_printf("dropped midi t(%d) r(%d)\n", tindex, rawindex);
										continue;
									}
									if (!find_midiregion(rawindex, ti.reg)) {
										verbose_printf("dropped midiregion\n");
										continue;
									}
									//verbose_printf("MIDI : %s : t(%d) r(%d) %llu(%llu)\n", ti.name.c_str(), tindex, rawindex, start, ti.reg.startpos);
									int64_t signedstart = (int64_t)(start - ZERO_TICKS);
									if (signedstart < 0)
										signedstart = -signedstart;
									ti.reg.startpos = (uint64_t)(signedstart * _ratefactor);
									if (ti.reg.index != 65535) {
										_miditracks.push_back(ti);
									}
								}
							}
						}
					}
					count++;
				}
			}
		}
	}
	for (std::vector<track_t>::iterator tr = _miditracks.begin();
			tr != _miditracks.end(); /* noop */) {
		if ((*tr).reg.index == 65535) {
			tr = _miditracks.erase(tr);
		} else {
			tr++;
		}
	}
	return true;
}

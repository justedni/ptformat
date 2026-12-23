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
#ifndef PTFFORMAT_H
#define PTFFORMAT_H

#include <string>
#include <cstring>
#include <algorithm>
#include <vector>
#include <stdint.h>

#include "ptformat/visibility.h"

class LIBPTFORMAT_API PTFFormat {
public:
	PTFFormat();
	~PTFFormat();

	/* Return values:	0            success
				-1           error decrypting pt session
				-2           error detecting pt session
				-3           incompatible pt version
				-4           error parsing pt session
	*/
	int load(std::string const& path, int64_t targetsr);

	/* Return values:	0            success
				-1           error decrypting pt session
	*/
	int unxor(std::string const& path);

	struct wav_t {
		std::string filename;
		uint16_t    index;

		int64_t     posabsolute;
		int64_t     length;

		bool operator <(const struct wav_t& other) const {
			std::string a (this->filename);
			std::string b (other.filename);
			std::transform (a.begin(), a.end(), a.begin(), ::tolower);
			std::transform (b.begin(), b.end(), b.begin(), ::tolower);
			return a < b;
		}

		bool operator ==(const struct wav_t& other) const {
			return (this->filename == other.filename ||
				this->index == other.index);
		}

		wav_t (uint16_t idx = 0) : index (idx), posabsolute (0), length (0) {}
	};

	struct midi_ev_t {
		uint64_t pos;
		uint64_t length;
		uint8_t note;
		uint8_t velocity;
		midi_ev_t () : pos (0), length (0), note (0), velocity (0) {}
	};

	/* type: 1 pitch bend (-8192..8191), 2 controller, 3 program change, 4 mono aftertouch
	*/
	struct midi_cc_t {
		uint64_t pos;
		uint8_t type;
		uint8_t controller;
		int32_t value;
		midi_cc_t () : pos (0), type (2), controller (0), value (0) {}
	};

	struct automation_point_t {
		uint64_t pos;
		double   value;
		automation_point_t (uint64_t p = 0, double v = 0) : pos (p), value (v) {}
	};
	typedef std::vector<automation_point_t> automation_t;

	struct region_t {
		std::string name;
		uint16_t    index;
		int64_t     startpos;
		int64_t     sampleoffset;
		int64_t     length;
		wav_t       wave;
		std::vector<midi_ev_t> midi;
		std::vector<midi_cc_t> midi_cc;
		automation_t gain; // clip gain in dB, pos from gain_anchor
		int64_t gain_anchor; // where gain starts in the file, like sampleoffset

		bool operator ==(const region_t& other) const {
			return (this->index == other.index);
		}

		bool operator <(const region_t& other) const {
			std::string a (this->name);
			std::string b (other.name);
			std::transform (a.begin(), a.end(), a.begin(), ::tolower);
			std::transform (b.begin(), b.end(), b.begin(), ::tolower);
			return a < b;
		}
		region_t (uint16_t idx = 0) : index (idx), startpos (0), sampleoffset (0), length (0), gain_anchor (0) {}
	};

	struct track_t {
		std::string name;
		uint16_t    index;
		uint8_t     playlist;
		region_t    reg;
		bool        muted;
		uint8_t     overlap;
		int64_t     hidden_head;
		uint16_t    channel;
		uint16_t    color;

		bool operator <(const track_t& other) const {
			return (this->index < other.index);
		}

		bool operator ==(const track_t& other) const {
			return (this->index == other.index);
		}
		track_t (uint16_t idx = 0) : index (idx), playlist (0), muted (false), overlap (0), hidden_head (0), channel (idx), color (COLOR_NONE) {}
	};

	struct audio_track_t {
		std::string           name;
		std::vector<uint16_t> channels;
	};

	struct tracklist_entry_t {
		uint16_t    type;
		std::string name;
		bool        has_view;
		bool        shown;
		uint8_t     height;
		tracklist_entry_t () : type (0), has_view (false), shown (true), height (0) {}
	};

	/* Fade shape. type: 0 Standard, 1 S-Curve, 2 Preset Curve.
	*  preset (Preset Curve): the curve's number in Pro Tools' menu minus 4, -3: most convex, 0: linear, 3: most concave
	*/
	struct fade_shape_t {
		uint8_t type;
		int16_t preset;
		fade_shape_t () : type (0), preset (0) {}
	};

	struct fade_t {
		uint16_t     track;
		uint8_t      kind;
		int64_t      cut;
		int64_t      start;
		int64_t      length;
		uint8_t      slope;
		fade_shape_t in;
		fade_shape_t out;
		fade_t () : track (0), kind (0), cut (0), start (0), length (0), slope (0) {}
	};

	struct tempo_t {
		int64_t tick;
		double  bpm;
		int64_t beat;
		tempo_t () : tick (0), bpm (0), beat (0) {}
	};

	struct meter_t {
		int64_t  tick;
		uint32_t bar;
		uint32_t num;
		uint32_t den;
		meter_t () : tick (0), bar (0), num (0), den (0) {}
	};

	/* Colours (PT7 and later) are a position in Pro Tools' colour palette:
	*  25 + 24 * row + column, from the top left swatch. COLOR_NONE: not set,
	*  Pro Tools draws its default colour.
	*/
	enum { COLOR_NONE = 0xfffe };

	struct send_t {
		uint16_t            path;
		std::string         path_name;
		bool                active;
		bool                pre_fader;
		double              volume;
		bool                mute;
		std::vector<double> pans;
		automation_t        volume_automation;
		automation_t        mute_automation;
		std::vector<automation_t> pan_automation;
		send_t () : path (NO_PATH), active (true), pre_fader (false), volume (0), mute (false) {}
	};

	static const uint16_t NO_PATH = 0xffff;

	struct mixer_strip_t {
		std::string         name;
		double              volume;
		bool                mute;
		bool                active;
		std::vector<double> pans;
		bool                has_view;
		bool                shown;
		uint16_t            color;
		bool                solo;
		bool                solo_safe;
		automation_t        volume_automation;
		automation_t        mute_automation;
		std::vector<automation_t> pan_automation;
		uint16_t            input_path;
		uint16_t            output_path;
		std::string         output_name;
		std::vector<send_t> sends;
		mixer_strip_t () : volume (0), mute (false), active (true), has_view (false), shown (true), color (COLOR_NONE), solo (false), solo_safe (false), input_path (NO_PATH), output_path (NO_PATH) {}
	};

	struct plugin_t {
		uint8_t     slot;
		std::string name;
		bool        active;
		bool        multi_mono;
		plugin_t () : slot (0), active (true), multi_mono (false) {}
	};

	struct track_plugins_t {
		std::string           track;
		std::vector<plugin_t> plugins;
	};

	/* Memory location. kind: 0 None (no time), 1 Marker, 2 Selection
	*/
	struct marker_t {
		uint16_t    number;
		uint8_t     kind;
		bool        absolute;
		int64_t     start;
		int64_t     end;
		std::string name;
		std::string comment;
		marker_t () : number (0), kind (0), absolute (false), start (0), end (0) {}
	};

	bool find_track(uint16_t index, track_t& tt) const {
		std::vector<track_t>::const_iterator begin = _tracks.begin();
		std::vector<track_t>::const_iterator finish = _tracks.end();
		std::vector<track_t>::const_iterator found;

		track_t t (index);

		if ((found = std::find(begin, finish, t)) != finish) {
			tt = *found;
			return true;
		}
		return false;
	}

	bool find_region(uint16_t index, region_t& rr) const {
		std::vector<region_t>::const_iterator begin = _regions.begin();
		std::vector<region_t>::const_iterator finish = _regions.end();
		std::vector<region_t>::const_iterator found;

		region_t r;
		r.index = index;

		if ((found = std::find(begin, finish, r)) != finish) {
			rr = *found;
			return true;
		}
		return false;
	}
	
	bool find_miditrack(uint16_t index, track_t& tt) const {
		std::vector<track_t>::const_iterator begin = _miditracks.begin();
		std::vector<track_t>::const_iterator finish = _miditracks.end();
		std::vector<track_t>::const_iterator found;

		track_t t (index);

		if ((found = std::find(begin, finish, t)) != finish) {
			tt = *found;
			return true;
		}
		return false;
	}

	bool find_midiregion(uint16_t index, region_t& rr) const {
		std::vector<region_t>::const_iterator begin = _midiregions.begin();
		std::vector<region_t>::const_iterator finish = _midiregions.end();
		std::vector<region_t>::const_iterator found;

		region_t r (index);

		if ((found = std::find(begin, finish, r)) != finish) {
			rr = *found;
			return true;
		}
		return false;
	}

	bool find_wav(uint16_t index, wav_t& ww) const {
		std::vector<wav_t>::const_iterator begin = _audiofiles.begin();
		std::vector<wav_t>::const_iterator finish = _audiofiles.end();
		std::vector<wav_t>::const_iterator found;

		wav_t w (index);

		if ((found = std::find(begin, finish, w)) != finish) {
			ww = *found;
			return true;
		}
		return false;
	}

	static bool regionexistsin(std::vector<region_t> const& reg, uint16_t index) {
		std::vector<region_t>::const_iterator begin = reg.begin();
		std::vector<region_t>::const_iterator finish = reg.end();

		region_t r (index);

		if (std::find(begin, finish, r) != finish) {
			return true;
		}
		return false;
	}

	static bool wavexistsin (std::vector<wav_t> const& wv, uint16_t index) {
		std::vector<wav_t>::const_iterator begin = wv.begin();
		std::vector<wav_t>::const_iterator finish = wv.end();

		wav_t w (index);

		if (std::find(begin, finish, w) != finish) {
			return true;
		}
		return false;
	}

	uint8_t version () const { return _version; }
	int64_t sessionrate () const { return _sessionrate ; }
	const std::string& path () { return _path; }

	const std::vector<wav_t>&    audiofiles () const { return _audiofiles ; }
	const std::vector<region_t>& regions () const { return _regions ; }
	const std::vector<region_t>& midiregions () const { return _midiregions ; }
	const std::vector<track_t>&  tracks () const { return _tracks ; }
	const std::vector<track_t>&  miditracks () const { return _miditracks ; }
	const std::vector<fade_t>&   fades () const { return _fades ; }
	const std::vector<audio_track_t>&     audio_tracks () const { return _audio_tracks ; }
	const std::vector<tracklist_entry_t>& tracklist () const { return _tracklist ; }
	const std::vector<mixer_strip_t>&     mixer () const { return _mixer ; }
	const std::vector<track_plugins_t>&   plugins () const { return _plugins ; }
	const std::vector<marker_t>&          markers () const { return _markers ; }
	const std::vector<tempo_t>&  tempos () const { return _tempos ; }
	const std::vector<meter_t>&  meters () const { return _meters ; }
	uint32_t tempos_unread () const { return _tempos_unread ; }

	const unsigned char* unxored_data () const { return _ptfunxored; }
	uint64_t             unxored_size () const { return _len; }

private:

	std::vector<wav_t>    _audiofiles;
	std::vector<region_t> _regions;
	std::vector<region_t> _midiregions;
	std::vector<track_t>  _tracks;
	std::vector<track_t>  _miditracks;
	std::vector<fade_t>   _fades;
	std::vector<audio_track_t>     _audio_tracks;
	std::vector<tracklist_entry_t> _tracklist;
	std::vector<mixer_strip_t>     _mixer;
	std::vector<track_plugins_t>   _plugins;
	std::vector<std::pair<std::string, std::string> > _plugin_list;
	std::vector<marker_t>          _markers;
	std::vector<tempo_t>  _tempos;
	std::vector<meter_t>  _meters;
	uint32_t              _tempos_unread;

	std::string _path;

	unsigned char* _ptfunxored;
	uint64_t       _len;
	int64_t        _sessionrate;
	uint8_t        _version;
	uint8_t*       _product;
	int64_t        _targetrate;
	/* double: positions past 2^24 samples do not fit a float's mantissa. */
	double         _ratefactor;
	bool           is_bigendian;

	struct block_t {
		uint8_t zmark;			// 'Z'
		uint16_t block_type;		// type of block
		uint32_t block_size;		// size of block
		uint16_t content_type;		// type of content
		uint32_t offset;		// offset in file
		std::vector<block_t> child;	// vector of child blocks
	};
	std::vector<block_t> blocks;

	bool jumpback(uint32_t *currpos, unsigned char *buf, const uint32_t maxoffset, const unsigned char *needle, const uint32_t needlelen);
	bool jumpto(uint32_t *currpos, unsigned char *buf, const uint32_t maxoffset, const unsigned char *needle, const uint32_t needlelen);
	bool foundin(std::string const& haystack, std::string const& needle);
	int64_t foundat(unsigned char *haystack, uint64_t n, const char *needle);

	std::string parsestring(uint32_t pos);
	const std::string get_content_description(uint16_t ctype);
	int parse(void);
	void parseblocks(void);
	bool parseheader(void);
	bool parserest(void);
	bool parseaudio(void);
	bool parsemidi(void);
	void parsefades(void);
	void parsetempo(void);
	void parsetracklist(void);
	void parsemixer(void);
	void parsemarkers(void);
	bool parse_old_strip(const block_t& strip, size_t nch, mixer_strip_t& m);
	uint16_t strip_color(const block_t& strip) const;
	automation_t automation(const block_t& b, double scale) const;
	automation_t old_automation(const block_t& b, double scale) const;
	std::vector<std::pair<uint64_t, automation_t> > clip_gains() const;
	void strip_solo(const block_t& strip, mixer_strip_t& m) const;
	void parse_plugin_list(void);
	void strip_plugins(const block_t& strip, const std::string& name);
	const block_t* find_nested(const block_t& b, uint16_t ctype) const;
	bool parse_path(const block_t& io, send_t& s) const;
	const block_t* find_views(const block_t& b) const;
	bool text_at(uint32_t p, const char *text) const;
	const block_t* find_block(const std::vector<block_t>& blks, uint16_t ctype) const;
	bool parse_fade_entry(uint32_t sizes, uint32_t vals, uint32_t end, uint32_t kindpos, fade_t& f);
	fade_shape_t parse_fade_shape(uint32_t p, uint32_t end);
	void add_fade(const std::vector<fade_t>& list, const std::vector<bool>& valid, uint16_t track, uint32_t index, uint64_t cut);
	void dump(void);
	bool parse_block_at(uint32_t pos, struct block_t *b, struct block_t *parent, int level);
	void dump_block(struct block_t& b, int level);
	bool parse_version();
	void parse_region_info(uint32_t j, block_t& blk, region_t& r);
	void parse_three_point(uint32_t j, uint64_t& start, uint64_t& offset, uint64_t& length);
	bool parse_placement(uint32_t j, uint32_t end, uint64_t& start, uint64_t& length, uint64_t& hidden);
	uint8_t gen_xor_delta(uint8_t xor_value, uint8_t mul, bool negative);
	void setrates(void);
	void cleanup(void);
	void free_block(struct block_t& b);
	void free_all_blocks(void);
};

#endif

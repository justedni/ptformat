/*
 * libptformat - a library to read ProTools sessions
 *
 * Copyright (C) 2015  Damien Zammit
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

#include "ptformat/ptformat.h"
#include <inttypes.h> // PRIxyy
#include <cstdio>
#include <map>
#include <stdlib.h>
#include <string>

using namespace std;
using std::string;

static std::string
fadeshape(const PTFFormat::fade_shape_t& s) {
	char buf[32];
	switch (s.type) {
	case 0:
		return "Standard";
	case 1:
		return "S-Curve";
	case 2:
		// Pro Tools numbers its preset curves 1 to 7
		snprintf(buf, sizeof(buf), "Preset %d", s.preset + 4);
		return buf;
	}
	snprintf(buf, sizeof(buf), "type %d", s.type);
	return buf;
}

static void
print_automation(const char* name, const PTFFormat::automation_t& a) {
	if (a.size() < 2)
		return;
	printf("  %s:", name);
	for (PTFFormat::automation_t::const_iterator p = a.begin(); p != a.end(); ++p)
		printf(" %" PRIu64 "@%g", p->pos, p->value);
	printf("\n");
}

int main (int argc, char **argv) {
	PTFFormat ptf;
	int ok;

	if (argc == 1) {
		printf("No ptf file specified, quit\n");
		exit(0);
	}

	ok = ptf.load(argv[1], 48000);

	switch (ok) {
	default:
	case -1:
		printf("Cannot decrypt ptf, quit\n");
		exit(-1);
		break;
	case -2:
		printf("Cannot extract version from ptf, quit\n");
		exit(-1);
		break;
	case -3:
		printf("Unsupported ptf version, quit\n");
		exit(-1);
		break;
	case -4:
		printf("Cannot parse ptf, quit\n");
		exit(-1);
		break;
	case 0:
		printf("ProTools %d Session: Samplerate = %" PRId64 "Hz\nTarget samplerate = 48000\n\n", ptf.version(), ptf.sessionrate());
		printf("%zu wavs, %zu regions, %zu active regions\n\n",
			ptf.audiofiles().size(),
			ptf.regions().size(),
			ptf.tracks().size()
			);
		printf("Audio file (WAV#) @ offset, length:\n");
		for (vector<PTFFormat::wav_t>::const_iterator
				a = ptf.audiofiles().begin();
				a != ptf.audiofiles().end(); ++a) {
			printf("`%s` w(%d) @ %" PRIu64 ", %" PRIu64 "\n",
				a->filename.c_str(),
				a->index,
				a->posabsolute,
				a->length);
		}

		printf("\nRegion (Region#) (WAV#) @ into-sample, length:\n");
		for (vector<PTFFormat::region_t>::const_iterator
				a = ptf.regions().begin();
				a != ptf.regions().end(); ++a) {
			printf("`%s` r(%d) w(%d) @ %" PRIu64 ", %" PRIu64 "\n",
				a->name.c_str(),
				a->index,
				a->wave.index,
				a->sampleoffset,
				a->length);
			if (!a->gain.empty()) {
				printf("  gain from %" PRId64 ":", a->gain_anchor);
				for (PTFFormat::automation_t::const_iterator g = a->gain.begin(); g != a->gain.end(); ++g)
					printf(" %" PRIu64 "@%g", g->pos, g->value);
				printf("\n");
			}
		}

		printf("\nMIDI Region (Region#) @ into-sample, length:\n");
		for (vector<PTFFormat::region_t>::const_iterator
			a = ptf.midiregions().begin();
			a != ptf.midiregions().end(); ++a) {
			printf("`%s` r(%d) @ %" PRIu64 ", %" PRIu64 "\n",
				a->name.c_str(),
				a->index,
				a->sampleoffset,
				a->length);
			for (vector<PTFFormat::midi_ev_t>::const_iterator
					b = a->midi.begin();
					b != a->midi.end(); ++b) {
				printf("    MIDI: n(%d) v(%d) @ %" PRIu64 ", %" PRIu64 "\n",
					b->note, b->velocity,
					b->pos, b->length);
			}
			for (vector<PTFFormat::midi_cc_t>::const_iterator
					b = a->midi_cc.begin();
					b != a->midi_cc.end(); ++b) {
				if (b->type == 2)
					printf("    CC: c(%d) v(%d) @ %" PRIu64 "\n",
						b->controller, b->value, b->pos);
				else
					printf("    %s: v(%d) @ %" PRIu64 "\n",
						b->type == 1 ? "PB" : b->type == 3 ? "PC" : "AT", b->value, b->pos);
			}
		}

		printf("\nTrack name (Track#) (Region#) @ Absolute:\n");
		for (vector<PTFFormat::track_t>::const_iterator
				a = ptf.tracks().begin();
				a != ptf.tracks().end(); ++a) {
			printf("`%s` t(%d) r(%d) @ %" PRIu64,
				a->name.c_str(),
				a->index,
				a->reg.index,
				a->reg.startpos);
			// Placement state, when it isn't the default
			if (a->muted)
				printf(" muted");
			if (a->overlap == 1 || a->overlap == 2)
				printf(" overlap(%d)", a->overlap);
			if (a->hidden_head)
				printf(" hidden(%" PRId64 ")", a->hidden_head);
			if (a->color != PTFFormat::COLOR_NONE)
				printf(" color(%d)", a->color);
			if (a->channel != a->index)
				printf(" channel(%d)", a->channel);
			printf("\n");
		}

		printf("\nMIDI Track name (MIDITrack#) (MIDIRegion#) @ Absolute:\n");
		for (vector<PTFFormat::track_t>::const_iterator
				a = ptf.miditracks().begin();
				a != ptf.miditracks().end(); ++a) {
			printf("`%s` mt(%d) mr(%d) @ %" PRIu64 "\n",
				a->name.c_str(),
				a->index,
				a->reg.index,
				a->reg.startpos);
		}

		printf("\nTrack name (Track#) (WAV filename) @ Absolute + Into-sample, Length:\n");
		for (vector<PTFFormat::track_t>::const_iterator
				a = ptf.tracks().begin();
				a != ptf.tracks().end(); ++a) {
			printf("`%s` t(%d) (%s) @ %" PRIu64 " + %" PRIu64 ", %" PRIu64 "\n",
				a->name.c_str(),
				a->index,
				a->reg.wave.filename.c_str(),
				a->reg.startpos,
				a->reg.sampleoffset,
				a->reg.length
				);
		}

		if (!ptf.fades().empty()) {
			printf("\nFades (Track#) kind @ Start, Length (cut) slope, in shape / out shape:\n");
			for (vector<PTFFormat::fade_t>::const_iterator
					f = ptf.fades().begin();
					f != ptf.fades().end(); ++f) {
				const char *kind = f->kind == 1 ? "crossfade" : f->kind == 2 ? "fade-out" : f->kind == 3 ? "fade-in" : "unknown";
				const char *slope = f->slope == 1 ? "Equal Power" : f->slope == 2 ? "Equal Gain" : "slope ?";
				printf("t(%d) %s @ %" PRId64 ", %" PRId64 " (cut %" PRId64 ") %s, %s / %s\n",
					f->track, kind, f->start, f->length, f->cut, slope,
					fadeshape(f->in).c_str(), fadeshape(f->out).c_str());
			}
		}

		if (!ptf.tempos().empty() || ptf.tempos_unread()) {
			printf("\nTempo @ Tick: BPM (beat length in ticks):\n");
			for (vector<PTFFormat::tempo_t>::const_iterator
					t = ptf.tempos().begin();
					t != ptf.tempos().end(); ++t) {
				printf("@ %" PRId64 ": %g (%" PRId64 ")\n", t->tick, t->bpm, t->beat);
			}
			if (ptf.tempos_unread())
				printf("%u tempo entries not read\n", ptf.tempos_unread());
		}
		if (!ptf.meters().empty()) {
			printf("\nMeter @ Tick: Bar, Signature:\n");
			for (vector<PTFFormat::meter_t>::const_iterator
					m = ptf.meters().begin();
					m != ptf.meters().end(); ++m) {
				printf("@ %" PRId64 ": %u, %u/%u\n", m->tick, m->bar, m->num, m->den);
			}
		}
		if (!ptf.markers().empty()) {
			static const char *kinds[] = { "none", "marker", "selection" };
			printf("\nMemory location: Number, Kind, Position (samples, or ticks if Bar|Beat), Name, Comment:\n");
			for (vector<PTFFormat::marker_t>::const_iterator
					m = ptf.markers().begin();
					m != ptf.markers().end(); ++m) {
				printf("%u %s", m->number, m->kind < 3 ? kinds[m->kind] : "unknown");
				if (m->kind == 1)
					printf(" %s %" PRId64, m->absolute ? "@" : "@tick", m->start);
				else if (m->kind == 2)
					printf(" %s %" PRId64 "-%" PRId64, m->absolute ? "@" : "@tick", m->start, m->end);
				printf(" `%s`", m->name.c_str());
				if (!m->comment.empty())
					printf(" comment `%s`", m->comment.c_str());
				printf("\n");
			}
		}

		if (!ptf.audio_tracks().empty()) {
			printf("\nAudio track name: Channels:\n");
			for (vector<PTFFormat::audio_track_t>::const_iterator
					a = ptf.audio_tracks().begin();
					a != ptf.audio_tracks().end(); ++a) {
				printf("`%s`:", a->name.c_str());
				for (vector<uint16_t>::const_iterator c = a->channels.begin(); c != a->channels.end(); ++c)
					printf(" %d", *c);
				printf("\n");
			}
		}

		if (!ptf.tracklist().empty()) {
			printf("\nTrack list: Type, Name, View:\n");
			for (vector<PTFFormat::tracklist_entry_t>::const_iterator
					t = ptf.tracklist().begin();
					t != ptf.tracklist().end(); ++t) {
				printf("%d `%s`", t->type, t->name.c_str());
				if (t->has_view)
					printf(" %s", t->shown ? "shown" : "hidden");
				if (t->height)
					printf(" height(%d)", t->height);
				printf("\n");
			}
		}

		if (!ptf.mixer().empty()) {
			printf("\nMixer: Name, Fader (dB), Pans:\n");
			map<uint16_t, int> outputs;
			uint16_t main_output = PTFFormat::NO_PATH;
			for (vector<PTFFormat::mixer_strip_t>::const_iterator
					m = ptf.mixer().begin();
					m != ptf.mixer().end(); ++m) {
				if (m->output_path != PTFFormat::NO_PATH && ++outputs[m->output_path] > outputs[main_output])
					main_output = m->output_path;
				for (vector<PTFFormat::send_t>::const_iterator s = m->sends.begin(); s != m->sends.end(); ++s)
					outputs[s->path];
			}
			for (vector<PTFFormat::mixer_strip_t>::const_iterator
					m = ptf.mixer().begin();
					m != ptf.mixer().end(); ++m) {
				printf("`%s` %.1f", m->name.c_str(), m->volume);
				for (vector<double>::const_iterator p = m->pans.begin(); p != m->pans.end(); ++p)
					printf(" pan(%g)", *p);
				if (m->mute)
					printf(" muted");
				if (!m->active)
					printf(" inactive");
				if (m->has_view && !m->shown)
					printf(" hidden");
				if (m->color != PTFFormat::COLOR_NONE)
					printf(" color(%d)", m->color);
				if (m->solo)
					printf(" solo");
				if (m->solo_safe)
					printf(" solosafe");
				if (m->input_path != PTFFormat::NO_PATH && outputs.count(m->input_path))
					printf(" in(%d)", m->input_path);
				if (m->output_path != main_output && m->output_path != PTFFormat::NO_PATH) {
					printf(" out(%d", m->output_path);
					if (!m->output_name.empty())
						printf(" `%s`", m->output_name.c_str());
					printf(")");
				}
				printf("\n");
				for (vector<PTFFormat::send_t>::const_iterator s = m->sends.begin(); s != m->sends.end(); ++s) {
					printf("  send(%d", s->path);
					if (!s->path_name.empty())
						printf(" `%s`", s->path_name.c_str());
					printf(") %.1f", s->volume);
					if (s->pre_fader)
						printf(" pre");
					for (vector<double>::const_iterator p = s->pans.begin(); p != s->pans.end(); ++p)
						printf(" pan(%g)", *p);
					if (s->mute)
						printf(" muted");
					if (!s->active)
						printf(" inactive");
					printf("\n");
					print_automation("send volume", s->volume_automation);
					print_automation("send mute", s->mute_automation);
					for (size_t p = 0; p < s->pan_automation.size(); p++)
						print_automation(p ? "send pan 2" : "send pan 1", s->pan_automation[p]);
				}
				print_automation("volume", m->volume_automation);
				print_automation("mute", m->mute_automation);
				for (size_t p = 0; p < m->pan_automation.size(); p++)
					print_automation(p ? "pan 2" : "pan 1", m->pan_automation[p]);
			}
		}

		if (!ptf.plugins().empty()) {
			printf("\nPlugins: Track, Slot, Name:\n");
			for (vector<PTFFormat::track_plugins_t>::const_iterator
					t = ptf.plugins().begin();
					t != ptf.plugins().end(); ++t)
				for (vector<PTFFormat::plugin_t>::const_iterator p = t->plugins.begin(); p != t->plugins.end(); ++p)
					printf("`%s` %c `%s`%s%s\n", t->track.c_str(), 'A' + p->slot, p->name.c_str(),
						p->multi_mono ? " multimono" : "", p->active ? "" : " inactive");
		}
		break;
	}
	exit(0);
}

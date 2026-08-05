/* Copyright (C) 2025-2026 RidgeRun, LLC (http://www.ridgerun.com)
 *
 * SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary
 */

#ifndef GST_BROWSER_SDP_H
#define GST_BROWSER_SDP_H

#include <glib.h>

#define SDP_MEDIA_MAX 8
#define SDP_MEDIA_NAME_MAX 256
#define SDP_MEDIA_PAYLOAD_MAX 32

G_BEGIN_DECLS

typedef struct Sdp_ Sdp;
typedef struct Media_ Media;
typedef struct Payload_ Payload;

enum MediaType
{
  MEDIA_TYPE_VIDEO = 0,
  MEDIA_TYPE_OTHER,
};

enum PayloadFormat
{
  PAYLOAD_FORMAT_H264 = 0,
  PAYLOAD_FORMAT_OTHER,
};

enum H264PacketizationMode
{
  H264_PACKETIZATION_MODE_SINGLE_NAL = 0,
  H264_PACKETIZATION_MODE_NON_INTERLEAVED,
  H264_PACKETIZATION_MODE_INTERLEAVED,
};

enum H264Profile
{
  H264_PROFILE_BASELINE = 0x42,
  H264_PROFILE_MAIN = 0x4D,
  H264_PROFILE_EXTENDED = 0x58,
  H264_PROFILE_HIGH = 0x64,
  H264_PROFILE_HIGH10 = 0x6E,
  H264_PROFILE_HIGH422 = 0x7A,
  H264_PROFILE_HIGH444 = 0xF4,
};

static const guint H264_PROFILE_CONSTRAINED = 0x80;

enum H264Level
{
  H264_LEVEL_10 = 0x0A, // QCIF (176x144) @ 15fps, Max bitrate: 64 kbps
  H264_LEVEL_11 = 0x0B, // CIF (352x288) @ 15fps, Max bitrate: 192 kbps
  H264_LEVEL_12 = 0x0C, // CIF @ higher fps, Max bitrate: 384 kbps
  H264_LEVEL_13 = 0x0D, // VGA (640x480) @ ~30fps, Max bitrate: 768 kbps
  H264_LEVEL_20 = 0x14, // 352x288 @ 30fps, Max bitrate: 2 Mbps
  H264_LEVEL_21 = 0x15, // 352x576 @ 30fps, Max bitrate: 4 Mbps
  H264_LEVEL_22 = 0x16, // 720x288 @ 30fps, Max bitrate: 4 Mbps
  H264_LEVEL_30 = 0x1E, // 720x480 @ 30fps, Max bitrate: 10 Mbps
  H264_LEVEL_31 = 0x1F, // 1280x720 @ 30fps, Max bitrate: 14 Mbps
  H264_LEVEL_32 = 0x20, // 1280x720 @ 60fps, Max bitrate: 20 Mbps
  H264_LEVEL_40 = 0x28, // 1920x1080 @ 30fps, Max bitrate: 20 Mbps
  H264_LEVEL_41 = 0x29, // 1920x1080 @ 60fps, Max bitrate: 50 Mbps
  H264_LEVEL_42 = 0x2A, // 2048x1024 @ 60fps, Max bitrate: 50 Mbps
  H264_LEVEL_50 = 0x32, // 2560x1920 @ 30fps, Max bitrate: 135 Mbps
  H264_LEVEL_51 = 0x33, // 3840x2160 @ 30fps, Max bitrate: 240 Mbps
  H264_LEVEL_52 = 0x34, // 4096x2304 @ 30fps, Max bitrate: 240 Mbps
  H264_LEVEL_60 = 0x3C, // 7680x4320 @ 30fps, Max bitrate: 480 Mbps
  H264_LEVEL_61 = 0x3D, // 7680x4320 @ 60fps, Max bitrate: 800 Mbps
  H264_LEVEL_62 = 0x3E  // 8192x4320 @ 60fps, Max bitrate: 800 Mbps
};

struct Payload_
{
  guint type;
  enum PayloadFormat format;
  enum H264PacketizationMode packetization_mode;
  gboolean level_asymmetry_allowed;
  gboolean constrained;
  enum H264Profile profile;
  enum H264Level level;
};

struct Media_
{
  enum MediaType type;
  gchar *ufrag;
  gchar *pwd;
  GHashTable *payloads;
};

struct Sdp_
{
  GSList *medias;
};

gboolean sdp_parse (Sdp *sdp, const gchar *sdp_string);
Sdp *sdp_new (void);
void sdp_free (Sdp *sdp);

Media *media_new (void);
void media_free (Media *media);

Payload *payload_new (void);
void payload_free (Payload *payload);

gchar *sdp_to_string (const Sdp *sdp);
GString *string_append_sdp (GString *builder, const Sdp *sdp, guint level);
GString *string_append_media (
    GString *builder, const Media *media, guint level);
GString *string_append_payload (
    GString *builder, const Payload *payload, guint level);

const gchar *media_type_to_string (enum MediaType val);
const gchar *payload_format_to_string (enum PayloadFormat val);
const gchar *h264_packetization_to_string (enum H264PacketizationMode val);
const gchar *h264_profile_to_string (enum H264Profile val);
const gchar *h264_level_to_string (enum H264Level val);

G_END_DECLS

#endif // GST_BROWSER_SDP_H

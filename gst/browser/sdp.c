/* Copyright (C) 2025-2026 RidgeRun, LLC (http://www.ridgerun.com)
 *
 * SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary
 */

#include <string.h>

#include "sdp.h"

static const guint INDENT = 2;

static gboolean parse_media_line (Sdp *sdp, const gchar *line);
static gboolean parse_media_ufrag (Sdp *sdp, const gchar *line);
static gboolean parse_media_pwd (Sdp *sdp, const gchar *line);
static gboolean parse_payload_line (Sdp *sdp, const gchar *line);
static gboolean parse_payload_fmt (Sdp *sdp, const gchar *line);

typedef gboolean (*ParseCallback) (Sdp *sdp, const gchar *line);
typedef struct ParseMap
{
  const gchar *prefix;
  ParseCallback cb;
} ParseMap;

static const ParseMap map[] = {
  { "m=", parse_media_line },
  { "a=ice-ufrag:", parse_media_ufrag },
  { "a=ice-pwd:", parse_media_pwd },
  { "a=rtpmap:", parse_payload_line },
  { "a=fmtp:", parse_payload_fmt },
  { NULL, NULL },
};

Sdp *
sdp_new (void)
{
  return g_slice_new0 (Sdp);
}

void
sdp_free (Sdp *sdp)
{
  if (!sdp) {
    return;
  }

  g_slist_free_full (sdp->medias, (GDestroyNotify)media_free);

  g_slice_free (Sdp, sdp);
}

Media *
media_new (void)
{
  Media *media = g_slice_new0 (Media);

  media->payloads = g_hash_table_new_full (
      g_direct_hash, g_direct_equal, NULL, (GDestroyNotify)payload_free);

  return media;
}
void
media_free (Media *media)
{
  if (!media) {
    return;
  }

  g_free (media->ufrag);
  g_free (media->pwd);
  g_hash_table_unref (media->payloads);

  g_slice_free (Media, media);
}

Payload *
payload_new (void)
{
  return g_slice_new0 (Payload);
}

void
payload_free (Payload *payload)
{
  if (!payload) {
    return;
  }

  g_slice_free (Payload, payload);
}

static gboolean
parse_media_line (Sdp *sdp, const gchar *line)
{
  g_return_val_if_fail (sdp, FALSE);
  g_return_val_if_fail (line, FALSE);

  Media *media = media_new ();
  sdp->medias = g_slist_prepend (sdp->medias, media);

  gchar **tokens = g_strsplit (line, " ", -1);

  const gchar *type = tokens[0] + 2; // m=video XXX YYY ZZZ -> video
  if (!g_strcmp0 (type, "video")) {
    media->type = MEDIA_TYPE_VIDEO;
  } else {
    media->type = MEDIA_TYPE_OTHER;
  }

  g_strfreev (tokens);

  return TRUE;
}

static gboolean
parse_media_ufrag (Sdp *sdp, const gchar *line)
{
  gboolean ret = FALSE;

  g_return_val_if_fail (sdp, FALSE);
  g_return_val_if_fail (line, FALSE);

  /* The first item in the list is the last media added */
  Media *media = (Media *)sdp->medias->data;
  if (!media) {
    goto out;
  }
  media->ufrag = g_strndup (line + strlen ("a=ice-ufrag:"), SDP_MEDIA_NAME_MAX);

  ret = TRUE;

out:
  return ret;
}

static gboolean
parse_media_pwd (Sdp *sdp, const gchar *line)
{
  gboolean ret = FALSE;

  g_return_val_if_fail (sdp, FALSE);
  g_return_val_if_fail (line, FALSE);

  /* SDP is corrupted, no media yet */
  if (!sdp->medias) {
    goto out;
  }

  /* The first item in the list is the last media added */
  Media *media = (Media *)sdp->medias->data;
  if (!media) {
    goto out;
  }
  media->pwd = g_strndup (line + strlen ("a=ice-pwd:"), SDP_MEDIA_NAME_MAX);

  ret = TRUE;

out:
  return ret;
}

static Payload *
ensure_payload (Media *media, guint payload_type)
{
  g_return_val_if_fail (media, FALSE);

  Payload *payload
      = g_hash_table_lookup (media->payloads, GUINT_TO_POINTER (payload_type));
  if (!payload) {
    payload = payload_new ();
    g_hash_table_insert (
        media->payloads, GUINT_TO_POINTER (payload_type), payload);
  }

  payload->type = payload_type;

  return payload;
}

static gboolean
parse_payload_line (Sdp *sdp, const gchar *line)
{
  gchar **tokens = NULL;
  gboolean ret = FALSE;

  g_return_val_if_fail (sdp, FALSE);
  g_return_val_if_fail (line, FALSE);

  /* SDP is corrupted, no media yet */
  if (!sdp->medias) {
    goto exit;
  }

  /* The first item in the list is the last media added */
  Media *media = (Media *)sdp->medias->data;
  if (!media) {
    goto exit;
  }

  tokens = g_strsplit_set (line, ": /", -1);

  const guint base = 10;
  guint payload_type = g_ascii_strtoull (tokens[1], NULL, base);
  if (!payload_type) {
    goto exit;
  }

  Payload *payload = ensure_payload (media, payload_type);

  const gchar *format = tokens[2];
  if (!g_strcmp0 (format, "H264")) {
    payload->format = PAYLOAD_FORMAT_H264;
  } else {
    payload->format = PAYLOAD_FORMAT_OTHER;
  }

  return TRUE;

exit:
  g_strfreev (tokens);
  return ret;
}

static gboolean
parse_level_asymmetry_allowed (const gchar *val, gboolean *out)
{
  g_return_val_if_fail (val, FALSE);
  g_return_val_if_fail (out, FALSE);

  *out = !g_strcmp0 (val, "1");

  return TRUE;
}

static gboolean
parse_packetization_mode (const gchar *val, enum H264PacketizationMode *out)
{
  g_return_val_if_fail (val, FALSE);
  g_return_val_if_fail (out, FALSE);

  const guint base = 10;
  *out = g_ascii_strtoull (val, NULL, base);

  return TRUE;
}

static gboolean
parse_profile_level_id (const gchar *val, enum H264Profile *profile,
    enum H264Level *level, gboolean *constrained)
{
  guint64 num = 0;
  guint byte2 = 0;
  guint byte1 = 0;
  guint byte0 = 0;
  static const guint base = 16;
  static const guint mask = 0xFF;
  static const guint byte2_shift = 16;
  static const guint byte1_shift = 8;

  g_return_val_if_fail (val, FALSE);
  g_return_val_if_fail (profile, FALSE);
  g_return_val_if_fail (level, FALSE);
  g_return_val_if_fail (constrained, FALSE);

  num = g_ascii_strtoull (val, NULL, base);

  byte2 = (num >> byte2_shift) & mask;
  byte1 = (num >> byte1_shift) & mask;
  byte0 = num & mask;

  *profile = byte2;
  *level = byte0;
  *constrained = byte1 & H264_PROFILE_CONSTRAINED ? TRUE : FALSE;

  return TRUE;
}

gboolean
parse_payload_fmt (Sdp *sdp, const gchar *line)
{
  gboolean ret = FALSE;
  gchar **tokens = NULL;
  gchar **keyval = NULL;

  g_return_val_if_fail (sdp, FALSE);
  g_return_val_if_fail (line, FALSE);

  /* SDP is corrupted, no media yet */
  if (!sdp->medias) {
    goto exit;
  }

  /* The first item in the list is the last media added */
  Media *media = (Media *)sdp->medias->data;
  if (!media) {
    goto exit;
  }

  tokens = g_strsplit_set (line, ": ;", -1);

  const guint base = 10;
  guint payload_type = g_ascii_strtoull (tokens[1], NULL, base);
  if (!payload_type) {
    goto exit;
  }

  Payload *payload = ensure_payload (media, payload_type);

  for (gint i = 2; tokens[i]; i++) {
    keyval = g_strsplit (tokens[i], "=", -1);
    const gchar *key = keyval[0];
    const gchar *val = keyval[1];

    if (!g_strcmp0 (key, "level-asymmetry-allowed")) {
      if (!parse_level_asymmetry_allowed (
              val, &payload->level_asymmetry_allowed)) {
        goto error;
      }
    } else if (!g_strcmp0 (key, "packetization-mode")) {
      if (!parse_packetization_mode (val, &payload->packetization_mode)) {
        goto error;
      }
    } else if (!g_strcmp0 (key, "profile-level-id")) {
      if (!parse_profile_level_id (
              val, &payload->profile, &payload->level, &payload->constrained)) {
        goto error;
      }
    }

    g_strfreev (keyval);
    keyval = NULL;
  }

  ret = TRUE;

error:
  g_strfreev (keyval);

exit:
  g_strfreev (tokens);
  return ret;
}

static const ParseMap *
parse_map_match (const ParseMap *map, const gchar *line)
{
  const ParseMap *match = NULL;

  g_return_val_if_fail (map, NULL);
  g_return_val_if_fail (line, NULL);

  for (const ParseMap *iter = map; iter->prefix; iter++) {
    if (g_str_has_prefix (line, iter->prefix)) {
      match = iter;
      break;
    }
  }

  return match;
}

gboolean
sdp_parse (Sdp *sdp, const gchar *sdp_string)
{
  gboolean ret = FALSE;
  gchar **lines = NULL;

  g_return_val_if_fail (sdp, FALSE);
  g_return_val_if_fail (sdp_string, FALSE);

  lines = g_strsplit_set (sdp_string, "\r\n", -1);

  for (gchar **iter = lines; *iter; iter++) {
    const ParseMap *match = parse_map_match (map, *iter);

    if (!match) {
      continue;
    }

    if (!match->cb (sdp, *iter)) {
      ret = FALSE;
      goto out;
    }
  }

  ret = TRUE;

out:
  g_strfreev (lines);

  return ret;
}

GString *
string_append_payload (GString *builder, const Payload *payload, guint level)
{
  guint indent = INDENT * level;

  g_return_val_if_fail (payload, NULL);

  g_string_append_printf (builder,
      "payload: %d\n%*sformat: %s\n%*spacketization_mode: "
      "%s\n%*slevel_asymmetry_allowed: %d\n%*sconstrained: %d\n%*s"
      "profile: %s\n%*slevel: %s\n",
      payload->type, indent, "", payload_format_to_string (payload->format),
      indent, "", h264_packetization_to_string (payload->packetization_mode),
      indent, "", payload->level_asymmetry_allowed, indent, "",
      payload->constrained, indent, "",
      h264_profile_to_string (payload->profile), indent, "",
      h264_level_to_string (payload->level));

  return builder;
}

GString *
string_append_media (GString *builder, const Media *media, guint level)
{
  guint indent = INDENT * level;
  guint indent2 = INDENT * (level + 1);

  g_return_val_if_fail (builder, NULL);
  g_return_val_if_fail (media, NULL);

  g_string_append_printf (builder,
      "media: %s\n%*sufrag: %s\n%*spwd: %s\n%*spayloads:\n",
      media_type_to_string (media->type), indent, "", media->ufrag, indent, "",
      media->pwd, indent, "");

  GHashTableIter iter;
  Payload *payload = NULL;

  g_hash_table_iter_init (&iter, media->payloads);
  while (g_hash_table_iter_next (&iter, NULL, (gpointer *)&payload)) {
    g_string_append_printf (builder, "%*s- ", indent2, "");
    builder = string_append_payload (builder, payload, level + 2);
  }

  return builder;
}

GString *
string_append_sdp (GString *builder, const Sdp *sdp, guint level)
{
  guint indent = INDENT * level;

  g_return_val_if_fail (builder, NULL);
  g_return_val_if_fail (sdp, NULL);

  for (GSList *media = sdp->medias; media; media = g_slist_next (media)) {
    g_string_append_printf (builder, "%*s- ", indent, "");
    builder = string_append_media (builder, media->data, level + 1);
  }

  return builder;
}

gchar *
sdp_to_string (const Sdp *sdp)
{
  GString *builder = g_string_new ("");

  g_return_val_if_fail (sdp, NULL);

  string_append_sdp (builder, sdp, 0);

  return g_string_free (builder, FALSE);
}

const gchar *
media_type_to_string (enum MediaType val)
{
  switch (val) {
    case MEDIA_TYPE_VIDEO:
      return "video";
    default:
      return "other";
  }
}

const gchar *
payload_format_to_string (enum PayloadFormat val)
{
  switch (val) {
    case PAYLOAD_FORMAT_H264:
      return "h264";
    default:
      return "other";
  }
}

const gchar *
h264_packetization_to_string (enum H264PacketizationMode val)
{
  switch (val) {
    case H264_PACKETIZATION_MODE_SINGLE_NAL:
      return "single nal";
    case H264_PACKETIZATION_MODE_NON_INTERLEAVED:
      return "non interleaved";
    case H264_PACKETIZATION_MODE_INTERLEAVED:
      return "interleaved";
    default:
      return "unknown";
  }
}

const gchar *
h264_profile_to_string (enum H264Profile val)
{
  switch (val) {
    case H264_PROFILE_BASELINE:
      return "baseline";
    case H264_PROFILE_MAIN:
      return "main";
    case H264_PROFILE_EXTENDED:
      return "extended";
    case H264_PROFILE_HIGH:
      return "high";
    case H264_PROFILE_HIGH10:
      return "high 10";
    case H264_PROFILE_HIGH422:
      return "high 4:2:2";
    case H264_PROFILE_HIGH444:
      return "high 4:4:4";
    default:
      return "unknown";
  }
}
const gchar *
h264_level_to_string (enum H264Level val)
{
  switch (val) {
    case H264_LEVEL_10:
      return "1.0";
    case H264_LEVEL_11:
      return "1.1";
    case H264_LEVEL_12:
      return "1.2";
    case H264_LEVEL_13:
      return "1.3";
    case H264_LEVEL_20:
      return "2.0";
    case H264_LEVEL_21:
      return "2.1";
    case H264_LEVEL_22:
      return "2.2";
    case H264_LEVEL_30:
      return "3.0";
    case H264_LEVEL_31:
      return "3.1";
    case H264_LEVEL_32:
      return "3.2";
    case H264_LEVEL_40:
      return "4.0";
    case H264_LEVEL_41:
      return "4.1";
    case H264_LEVEL_42:
      return "4.2";
    case H264_LEVEL_50:
      return "5.0";
    case H264_LEVEL_51:
      return "5.1";
    case H264_LEVEL_52:
      return "5.2";
    case H264_LEVEL_60:
      return "6.0";
    case H264_LEVEL_61:
      return "6.1";
    case H264_LEVEL_62:
      return "6.2";
    default:
      return "unknown";
  }
}

/* Copyright (C) 2025-2026 RidgeRun, LLC (http://www.ridgerun.com)
 *
 * SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary
 */

#include "config.h"

#include <gst/gst.h>
#include <interfaces.h>
#include <libsoup/soup.h>
#include <nice.h>

#include "sdp.h"

#if SOUP_3
typedef SoupServerMessage SoupMsg;
#else
typedef SoupMessage SoupMsg;
#endif

static const gchar *gst_rr_browser_sink_message_get_method (SoupMsg *msg);
static SoupMessageHeaders *gst_rr_browser_sink_message_get_response_headers (
    SoupMsg *msg);
static SoupMessageBody *gst_rr_browser_sink_message_get_request_body (
    SoupMsg *msg);
static void gst_rr_browser_sink_message_set_response (SoupMsg *msg,
    const char *content_type, SoupMemoryUse use, char *body, gsize length);
static void gst_rr_browser_sink_message_set_status (
    SoupMsg *msg, guint status, const char *reason_phrase);

#define GST_RR_TYPE_BROWSER_SINK gst_rr_browser_sink_get_type ()

// NOLINTBEGIN
G_DECLARE_FINAL_TYPE (
    GstRrBrowserSink, gst_rr_browser_sink, GST_RR, BROWSER_SINK, GstBin)
// NOLINTEND

static void gst_rr_browser_sink_finalize (GObject *object);
static void gst_rr_browser_sink_set_property (
    GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec);
static void gst_rr_browser_sink_get_property (
    GObject *object, guint prop_id, GValue *value, GParamSpec *pspec);

static GstStateChangeReturn gst_rr_browser_sink_change_state (
    GstElement *element, GstStateChange transition);

static gboolean gst_rr_browser_sink_create_bin (GstRrBrowserSink *self);
static gboolean gst_rr_browser_sink_create_agent (GstRrBrowserSink *self);
static void gst_rr_browser_sink_destroy_agent (GstRrBrowserSink *self);
static gboolean gst_rr_browser_sink_init_dtls (GstRrBrowserSink *self);
static gboolean gst_rr_browser_sink_prepare_session (GstRrBrowserSink *self);
static void gst_rr_browser_sink_destroy_bin (GstRrBrowserSink *self);
static gboolean gst_rr_browser_sink_server_start (GstRrBrowserSink *self);
static void gst_rr_browser_sink_server_stop (GstRrBrowserSink *self);
static void gst_rr_browser_sink_candidate_gathering_done (
    NiceAgent *agent, guint stream_id, GstRrBrowserSink *self);
static void gst_rr_browser_sink_component_state_changed (NiceAgent *agent,
    guint stream_id, guint component_id, guint state, GstRrBrowserSink *self);

#if SOUP_3
static void gst_rr_browser_sink_handle_request (SoupServer *server,
    SoupMsg *msg, const char *path, GHashTable *query, GstRrBrowserSink *self);
static void gst_rr_browser_sink_serve_path (SoupServer *server, SoupMsg *msg,
    const char *path, GHashTable *query, GstRrBrowserSink *self);
#else
static void gst_rr_browser_sink_handle_request (SoupServer *server,
    SoupMsg *msg, const char *path, GHashTable *query,
    SoupClientContext *context, GstRrBrowserSink *self);
static void gst_rr_browser_sink_serve_path (SoupServer *server, SoupMsg *msg,
    const char *path, GHashTable *query, SoupClientContext *context,
    GstRrBrowserSink *self);
#endif
static gchar *gst_rr_browser_sink_generate_answer (
    GstRrBrowserSink *self, const gchar *remote_sdp);
static void gst_rr_browser_sink_wait_for_candidates (GstRrBrowserSink *self);
static gboolean gst_rr_browser_sink_start (GstRrBrowserSink *self);
static gboolean gst_rr_browser_sink_stop (GstRrBrowserSink *self);
static void gst_rr_browser_sink_install_block_probe (GstRrBrowserSink *self);
static void gst_rr_browser_sink_remove_block_probe (GstRrBrowserSink *self);
static GstPadProbeReturn gst_rr_browser_sink_block_probe (
    GstPad *pad, GstPadProbeInfo *info, gpointer user_data);

static gchar *create_local_candidate_sdp (NiceAgent *agent, guint stream_id);

struct _GstRrBrowserSink
{
  GstBin parent;

  GstBin *webrtc;
  GstElement *payloader;

  SoupServer *server;

  NiceAgent *agent;
  guint stream_id;
  gulong block_probe_id;

  GMutex gather_mutex;
  GCond gather_cond;
  gboolean candidate_gathering_done;
  GMutex request_mutex;

  gchar *address;
  guint port;
  gchar *endpoint;
  gchar *active_endpoint;
  gboolean reliable;
  gchar *serve_path;
  gchar *active_path;
};

#define NICESRC_NAME "src"
#define NICESINK_NAME "sink"
#define DTLSDEC_NAME "dec"
#define PAYLOADER_NAME "pay"

#define PROP_ADDRESS_DEFAULT "0.0.0.0"
#define PROP_PORT_DEFAULT 8080
#define PROP_ENDPOINT_DEFAULT "/endpoint"
#define PROP_RELIABLE_DEFAULT FALSE
#define PROP_SERVE_PATH_DEFAULT "."

enum
{
  PROP_0,
  PROP_ADDRESS,
  PROP_PORT,
  PROP_ENDPOINT,
  PROP_RELIABLE,
  PROP_SERVE_PATH,
};

G_DEFINE_TYPE (GstRrBrowserSink, gst_rr_browser_sink, GST_TYPE_BIN)

static GstStaticPadTemplate sink_factory // NOLINT
    = GST_STATIC_PAD_TEMPLATE ("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
        GST_STATIC_CAPS ("video/x-h264, "
                         "profile = (string) baseline, "
                         "stream-format = (string) avc"));

GST_DEBUG_CATEGORY_STATIC (gst_rr_browser_sink_debug); // NOLINT
#define GST_CAT_DEFAULT gst_rr_browser_sink_debug

static void
gst_rr_browser_sink_class_init (GstRrBrowserSinkClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GstElementClass *element_class = GST_ELEMENT_CLASS (klass);

  object_class->finalize = gst_rr_browser_sink_finalize;
  object_class->set_property = gst_rr_browser_sink_set_property;
  object_class->get_property = gst_rr_browser_sink_get_property;

  // NOLINTBEGIN
  g_object_class_install_property (object_class, PROP_ADDRESS,
      g_param_spec_string ("address", "Address",
          "The address to bind to in order to listen for network requests "
          "(\"0.0.0.0\" means any available addresses)",
          PROP_ADDRESS_DEFAULT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
              | GST_PARAM_MUTABLE_READY));

  g_object_class_install_property (object_class, PROP_PORT,
      g_param_spec_uint ("port", "Port",
          "The port to use to listen for network requests", 0, G_MAXUINT32,
          PROP_PORT_DEFAULT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
              | GST_PARAM_MUTABLE_READY));

  g_object_class_install_property (object_class, PROP_ENDPOINT,
      g_param_spec_string ("endpoint", "Endpoint",
          "The endpoint (as in http://<ip>:<port>/<endpoint> to use to receive "
          "requests. It may include or not the leading \"/\"."
          "(\"/\" or NULL are not allowed)",
          PROP_ENDPOINT_DEFAULT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
              | GST_PARAM_MUTABLE_READY));

  g_object_class_install_property (object_class, PROP_RELIABLE,
      g_param_spec_boolean ("reliable", "Reliable", "Use reliable ICE agents",
          PROP_RELIABLE_DEFAULT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
              | GST_PARAM_MUTABLE_READY));

  g_object_class_install_property (object_class, PROP_SERVE_PATH,
      g_param_spec_string ("serve-path", "Serve Path",
          "The local path to serve. This is a development convenience "
          "typically "
          "used to host the web UI showing the stream. Set to NULL or an empty "
          "string to disable the dev server. Files will be served at "
          "http://<ip>:<port>/",
          PROP_SERVE_PATH_DEFAULT,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
              | GST_PARAM_MUTABLE_READY));

  // NOLINTEND

  gst_element_class_set_static_metadata (element_class, "RidgeRun Browser Sink",
      "Sink/Video/Network", "Render low-latency streams to a browser window",
      "Michael Gruner <michael.gruner@ridgerun.com>");

  element_class->change_state
      = GST_DEBUG_FUNCPTR (gst_rr_browser_sink_change_state);

  gst_element_class_add_pad_template (
      element_class, gst_static_pad_template_get (&sink_factory));

  GST_DEBUG_CATEGORY_INIT (
      gst_rr_browser_sink_debug, "rrbrowsersink", 0, "RidgeRun Browser Sink");
}

static void
gst_rr_browser_sink_init (GstRrBrowserSink *self)
{
  GstElementClass *klass = GST_ELEMENT_GET_CLASS (self);
  GstPadTemplate *templ = NULL;
  GstPad *ghostpad = NULL;

  self->port = PROP_PORT_DEFAULT;
  self->address = g_strdup (PROP_ADDRESS_DEFAULT);
  self->endpoint = g_strdup (PROP_ENDPOINT_DEFAULT);
  self->active_endpoint = NULL;
  self->reliable = PROP_RELIABLE_DEFAULT;
  self->serve_path = g_strdup (PROP_SERVE_PATH_DEFAULT);
  self->active_path = NULL;
  self->webrtc = NULL;
  self->payloader = NULL;
  self->agent = NULL;
  self->stream_id = 0;
  self->block_probe_id = 0;
  self->server = NULL;

  g_mutex_init (&self->gather_mutex);
  g_cond_init (&self->gather_cond);
  self->candidate_gathering_done = FALSE;
  g_mutex_init (&self->request_mutex);

  templ = gst_element_class_get_pad_template (klass, "sink");
  ghostpad = gst_ghost_pad_new_no_target_from_template ("sink", templ);
  gst_element_add_pad (GST_ELEMENT (self), ghostpad);
}

static gboolean
gst_rr_browser_sink_create_bin (GstRrBrowserSink *self)
{
  GstBin *bin = GST_BIN (self);
  GError *error = NULL;
  GstPad *ghostpad = NULL;
  GstPad *staticpad = NULL;
  GstElement *element = NULL;

  g_return_val_if_fail (self, FALSE);

#if SOUP_3
  element = gst_parse_bin_from_description_full (" name=bin \
        rtpbin name=rtpbin latency=0 \
        dtlssrtpenc is-client=false name=enc connection-id=rrbrowsersink \
        dtlssrtpdec name=" DTLSDEC_NAME " connection-id=rrbrowsersink \
        rtph264pay name=" PAYLOADER_NAME " \
        aggregate-mode=zero-latency ! rtpbin.send_rtp_sink_0              \
        rtpbin.send_rtp_src_0 ! queue ! enc.rtp_sink_0 \
        rtpbin.send_rtcp_src_0 ! queue ! enc.rtcp_sink_0 \
        enc. ! queue ! nicesink async=false \
        sync=false max-lateness=-1 qos=false name=" NICESINK_NAME " \
        nicesrc name=" NICESRC_NAME " ! \
        queue ! " DTLSDEC_NAME ". \
        " DTLSDEC_NAME ".rtcp_src ! queue ! \
        rtpbin.recv_rtcp_sink_0",
      TRUE, NULL, (GstParseFlags)GST_PARSE_FLAG_FATAL_ERRORS, &error);
#else
  element = gst_parse_bin_from_description_full (" name=bin \
        rtpbin name=rtpbin latency=0 \
        dtlssrtpenc is-client=false name=enc connection-id=rrbrowsersink \
        dtlssrtpdec name=" DTLSDEC_NAME " connection-id=rrbrowsersink \
        rtph264pay name=" PAYLOADER_NAME " \
        ! rtpbin.send_rtp_sink_0              \
        rtpbin.send_rtp_src_0 ! queue ! enc.rtp_sink_0 \
        rtpbin.send_rtcp_src_0 ! queue ! enc.rtcp_sink_0 \
        enc. ! queue ! nicesink async=false \
        sync=false max-lateness=-1 qos=false name=" NICESINK_NAME " \
        nicesrc name=" NICESRC_NAME " ! \
        queue ! " DTLSDEC_NAME ". \
        " DTLSDEC_NAME ".rtcp_src ! queue ! \
        rtpbin.recv_rtcp_sink_0",
      TRUE, NULL, (GstParseFlags)GST_PARSE_FLAG_FATAL_ERRORS, &error);

#endif

  if (!element || error) {
    goto error;
  }

  gst_bin_add (bin, element);
  self->webrtc = GST_BIN (gst_object_ref (element));
  self->payloader = gst_bin_get_by_name (self->webrtc, PAYLOADER_NAME);

  gst_rr_browser_sink_init_dtls (self);

  staticpad = gst_element_get_static_pad (element, "sink");
  ghostpad = gst_element_get_static_pad (GST_ELEMENT (self), "sink");
  gst_ghost_pad_set_target (GST_GHOST_PAD (ghostpad), staticpad);
  gst_object_unref (staticpad);
  gst_object_unref (ghostpad);

  GST_INFO_OBJECT (self, "Successfully initialized the webrtc bin");

  return TRUE;

error: {
  const gchar *msg = "(no debug)";

  if (error && error->message) {
    msg = error->message;
  }

  GST_ELEMENT_ERROR (
      self, CORE, MISSING_PLUGIN, ("Error building the pipeline"), ("%s", msg));

  gst_clear_object (&element);
  g_clear_error (&error);

  return FALSE;
}
}

static void
gst_rr_browser_sink_add_local_addresses (GstRrBrowserSink *self)
{
  NiceAddress baseaddr = { 0 };
  GList *local_ips = NULL;

  g_return_if_fail (self);

  local_ips = nice_interfaces_get_local_ips (TRUE);

  for (GList *ip = local_ips; NULL != ip; ip = g_list_next (ip)) {
    const gchar *addr = ip->data;

    if (!nice_address_set_from_string (&baseaddr, addr)) {
      GST_DEBUG_OBJECT (self, "Skipping unsupported address %s", addr);
      continue;
    }

    nice_agent_add_local_address (self->agent, &baseaddr);
    GST_DEBUG_OBJECT (self, "Added local ICE address %s", addr);
  }
}

static gboolean
gst_rr_browser_sink_create_agent (GstRrBrowserSink *self)
{
  GstElement *tmp_element = NULL;
  gboolean reliable = FALSE;
  static const gchar *names[] = { NICESINK_NAME, NICESRC_NAME, NULL };

  g_return_val_if_fail (self, FALSE);

  self->candidate_gathering_done = FALSE;

  GST_OBJECT_LOCK (self);
  reliable = self->reliable;
  GST_OBJECT_UNLOCK (self);

  GST_DEBUG_OBJECT (
      self, "Creating agent in %sreliable mode", reliable ? "" : "non-");
  if (reliable) {
    self->agent = nice_agent_new_reliable (NULL, NICE_COMPATIBILITY_RFC5245);
  } else {
    self->agent = nice_agent_new (NULL, NICE_COMPATIBILITY_RFC5245);
  }

  g_object_set (self->agent, "controlling-mode", TRUE, "upnp", FALSE, "ice-tcp",
      FALSE, NULL);

  gst_rr_browser_sink_add_local_addresses (self);

  g_signal_connect (self->agent, "candidate-gathering-done",
      G_CALLBACK (gst_rr_browser_sink_candidate_gathering_done), self);
  g_signal_connect (self->agent, "component-state-changed",
      G_CALLBACK (gst_rr_browser_sink_component_state_changed), self);

  self->stream_id = nice_agent_add_stream (self->agent, 1);
  nice_agent_set_stream_name (self->agent, self->stream_id, "video");

  for (const gchar **name = names; *name; name++) {
    tmp_element = gst_bin_get_by_name (self->webrtc, *name);
    g_object_set (tmp_element, "agent", self->agent, "stream", self->stream_id,
        "component", 1, NULL);
    gst_object_unref (tmp_element);
  }

  GST_INFO_OBJECT (self, "Successfully initialized ICE agent");

  return TRUE;
}

static void
gst_rr_browser_sink_destroy_agent (GstRrBrowserSink *self)
{
  g_return_if_fail (self);

  g_mutex_lock (&self->gather_mutex);
  self->candidate_gathering_done = FALSE;
  g_cond_signal (&self->gather_cond);
  g_mutex_unlock (&self->gather_mutex);

  g_clear_object (&self->agent);
  self->stream_id = 0;
}

static gboolean
gst_rr_browser_sink_init_dtls (GstRrBrowserSink *self)
{
  GstElement *tmp_element = NULL;
  static const gchar *pem_data
      = "-----BEGIN CERTIFICATE-----\n"
        "MIIDDTCCAfWgAwIBAgIUB4NJ6gE+SuoDTQqq5LthFMp07BQwDQYJKoZIhvcNAQEL\n"
        "BQAwFjEUMBIGA1UEAwwLd2hlcC1zdHJlYW0wHhcNMjUwNzEyMDMzNjI0WhcNMjYw\n"
        "NzEyMDMzNjI0WjAWMRQwEgYDVQQDDAt3aGVwLXN0cmVhbTCCASIwDQYJKoZIhvcN\n"
        "AQEBBQADggEPADCCAQoCggEBALiouv5mu9NpKq7hWnZlIc+erHpF7fheSM8o6hFb\n"
        "2As9g21DuPH9U16TrH3OlNkKn1qHQumdjE1SDrKLBgxqFYNtQ4zwaGYGuWp8zDtE\n"
        "9DF4wlRIIbHkD7EK1dGusM9XRx+YPQNz0qCJVHHJZhgNTPtCn3GQmbvxNRCAc+J4\n"
        "yIx1etAQfuswCSPiADHc9DXJ69wiyLsP3C2s4MhjjP1ykaZQJD9ckvalaNim+RyQ\n"
        "KKRjEim+RPGIztr489Q50uYcCRT7/ZW7dJnD9vhS9/arUF6dPEfLoLrN8HgEDkWF\n"
        "HhltJY7r37xX8fC4+e7Rzy4ER/FaS6oLr7tNMHbKkPaQbAMCAwEAAaNTMFEwHQYD\n"
        "VR0OBBYEFOCP+gf/B2inXQpba6Ja3Y4cuzwqMB8GA1UdIwQYMBaAFOCP+gf/B2in\n"
        "XQpba6Ja3Y4cuzwqMA8GA1UdEwEB/wQFMAMBAf8wDQYJKoZIhvcNAQELBQADggEB\n"
        "AC5tlWsZjNY1hWxCjVCbblmTU1XmM72Hj9ZnIQy+iWutUk1ZYHQaX8j365ahhAjw\n"
        "Tf/J3QEnZEDfod51Fm3fCB+FXZCT4CvgFAgoZfZNTu9U+a/AZ8740dr+OyTj1nOH\n"
        "oJ6mNyMFBz37vJPaNIIOcYotdAguV5LGiXnpJmP9OXUgdy5y4vPcuWtERHIkciQ9\n"
        "ivP85cludORVaNJSwRc7xBseSAnAKB4tkKip5a+6sSA8HuxZrRf4apLprkoTAotw\n"
        "p2gdK0Ue8X0pSinqnAtcPTH0iK4w+ilWzBI9Z2bB0wrhgiyHW30ZNJ0ZBb2b/B1l\n"
        "aJFxN5aufnT4eVrb0QApIqU=\n"
        "-----END CERTIFICATE-----\n"
        "-----BEGIN PRIVATE KEY-----\n"
        "MIIEvgIBADANBgkqhkiG9w0BAQEFAASCBKgwggSkAgEAAoIBAQC4qLr+ZrvTaSqu\n"
        "4Vp2ZSHPnqx6Re34XkjPKOoRW9gLPYNtQ7jx/VNek6x9zpTZCp9ah0LpnYxNUg6y\n"
        "iwYMahWDbUOM8GhmBrlqfMw7RPQxeMJUSCGx5A+xCtXRrrDPV0cfmD0Dc9KgiVRx\n"
        "yWYYDUz7Qp9xkJm78TUQgHPieMiMdXrQEH7rMAkj4gAx3PQ1yevcIsi7D9wtrODI\n"
        "Y4z9cpGmUCQ/XJL2pWjYpvkckCikYxIpvkTxiM7a+PPUOdLmHAkU+/2Vu3SZw/b4\n"
        "Uvf2q1BenTxHy6C6zfB4BA5FhR4ZbSWO69+8V/HwuPnu0c8uBEfxWkuqC6+7TTB2\n"
        "ypD2kGwDAgMBAAECggEATubx97AoA36FWXI7OCmgV9mB80EcHKsUy0e9NCudVbg0\n"
        "ByUPyn6m99t7scnqeg765jCzm6TRBVzRoOKcdAOEK8MtQPScdzPaWDD5Bz5AZT8n\n"
        "MeIcW6mKNujdUholvIKbhlmDgI0l66iiZ3hZ4l8UjKv7+weBWPgI54MrgRKBBtqV\n"
        "FZLDdEI7JtwI+/4hu8VI8v37MPNpubRpzp5N4IUsSttp+YLvsKUSV4zoMEKgM1Dy\n"
        "wxCzJJkNwMqDRW7AkUDFzqK0Th4JI80jMYGDfnYXs/l7eCpm0stNElf3SxWXp4/l\n"
        "YCj1KEmzgtlPMpB2O6TZJxiISF0fUgciSkPPtk0J6QKBgQDw6heaJeFI4S4UrCpE\n"
        "NLcgzvBc19u2XHqmR8LYy+qPFcMuiwlEUnT6ovND1rS6Bx5pxyqcL02oIdXq1wd0\n"
        "T2bdc+FMi4SfGL74fxKr+FXDjVRmSp1pz2gz2AGfTr3Zygb0ut2csbra7KkHrrvX\n"
        "zrAOYCtDyQiZpAnEN/8F9GzDFwKBgQDEONqY4kDxamUnr0iI1141AzSdIquUhjRA\n"
        "2xOTgPSZVQx/6XfMut9S6mOQSt5cx3A1fWUUVm2hJxMcATEI5t6lhfwadzWuBY5Q\n"
        "cWalo5PQW2qly9V3HKvGIsZK2A23brIpCfixe3P/vqim28G+eOzuwnhvxKjN0q1G\n"
        "EwXZoKJh9QKBgEPXN9RBrIIQXyCVJsXULml/vLH4WzesLSGb/aN9MM0gLLlzj6V8\n"
        "rtJRhr1ovbXRAWB6JGac73pUJOAfs0qufWIJGr2qYCtJFaX2arSgls4dg1HW2yML\n"
        "s+U9g59v1gh5WqIZ6QQSDHNPx32RV/Y6jttNe4F4IALb7aAiwJ7VqLb7AoGBAIxw\n"
        "jLRDq2ueVMv0fpvCWWDj7HJS8C8bZqbMpdQ6xdZAsvOR6/aSAWjc7WnGzCPncn42\n"
        "Q3Qs78YZq2mtyKSwaMZbgTaH/9mPjG4y297NluvXohsMKrpXwPHMzdOfkyGojsck\n"
        "peSRkVKH6TmTq7Vh42J3ua91N8Qod2/iCZvbhp1JAoGBALyls6/ZLYq8jP0n+0AI\n"
        "V4sHDZecCabTTu+GDY8G3J0onfoApzqY+XNbYnshymhrw9QjMqU9xnw4ICkNJCON\n"
        "X2ofqYdKbjCFHmVwBEN7BQWBl6xZJm8bQ5HQgQxeTZPD4q9MWEAoT192dGrLE8I5\n"
        "TlwAxo+I3ZQzvLB+gXPtpbED\n"
        "-----END PRIVATE KEY-----\n";

  g_return_val_if_fail (self, FALSE);
  g_return_val_if_fail (self->webrtc, FALSE);

  tmp_element = gst_bin_get_by_name (self->webrtc, DTLSDEC_NAME);
  g_object_set (tmp_element, "pem", pem_data, NULL);
  gst_object_unref (tmp_element);

  GST_INFO_OBJECT (self, "Successfully initialized DTLS");

  return TRUE;
}

static gboolean
gst_rr_browser_sink_server_start (GstRrBrowserSink *self)
{
  GError *error = NULL;
  GSocketAddress *address = NULL;
  gboolean invalid_endpoint = TRUE;

  g_return_val_if_fail (self, FALSE);

  GST_OBJECT_LOCK (self);
  invalid_endpoint = NULL == self->endpoint || !g_strcmp0 ("/", self->endpoint);
  GST_OBJECT_UNLOCK (self);

  if (invalid_endpoint) {
    goto endpoint_error;
  }

  GST_OBJECT_LOCK (self);
  address = g_inet_socket_address_new_from_string (self->address, self->port);
  if (self->endpoint[0] != '/') {
    self->active_endpoint = g_strdup_printf ("/%s", self->endpoint);
  } else {
    self->active_endpoint = g_strdup (self->endpoint);
  }
  self->active_path = g_strdup (self->serve_path);
  GST_OBJECT_UNLOCK (self);

  GST_DEBUG_OBJECT (self, "Using \"%s\" endpoint", self->active_endpoint);

  self->server = soup_server_new (
      "server-header", "RidgeRun GStreamer Browser Sink", NULL);
  soup_server_add_handler (self->server, self->active_endpoint,
      (SoupServerCallback)gst_rr_browser_sink_handle_request, self, NULL);

  if (self->active_path) {
    GST_DEBUG_OBJECT (self, "Serving \"%s\" path", self->active_path);
    soup_server_add_handler (self->server, "/",
        (SoupServerCallback)gst_rr_browser_sink_serve_path, self, NULL);
  } else {
    GST_DEBUG_OBJECT (self, "Serving disabled");
  }

  soup_server_listen (
      self->server, address, (SoupServerListenOptions)0, &error); // NOLINT
  if (error) {
    goto soup_error;
  }

  GST_INFO_OBJECT (self, "Successfully started web server");

  return TRUE;

soup_error: {
  const gchar *msg = "(no debug)";

  if (error && error->message) {
    msg = error->message;
  }

  GST_ELEMENT_ERROR (
      self, LIBRARY, FAILED, ("Error starting web server"), ("%s", msg));

  g_clear_object (&self->server);
  g_clear_error (&error);

  return FALSE;
}

endpoint_error:
  GST_ELEMENT_ERROR (self, LIBRARY, SETTINGS,
      ("The endpoint \"%s\" is not allowed.", self->endpoint), NULL);
  return FALSE;
}

static void
gst_rr_browser_sink_server_stop (GstRrBrowserSink *self)
{
  g_return_if_fail (self);
  g_return_if_fail (self->server);

  soup_server_remove_handler (self->server, self->active_endpoint);
  soup_server_disconnect (self->server);

  g_clear_object (&self->server);
  g_clear_pointer (&self->active_endpoint, g_free);
  g_clear_pointer (&self->active_path, g_free);

  GST_INFO_OBJECT (self, "Successfully stopped the web server");
}

static void
gst_rr_browser_sink_set_property (
    GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
  GstRrBrowserSink *self = GST_RR_BROWSER_SINK (object);

  /* Silence unused parameters */
  (void)pspec;

  GST_OBJECT_LOCK (self);

  switch (prop_id) {
    case PROP_PORT:
      self->port = g_value_get_uint (value);
      break;
    case PROP_ADDRESS:
      g_free (self->address);
      self->address = g_value_dup_string (value);
      break;
    case PROP_ENDPOINT:
      g_free (self->endpoint);
      self->endpoint = g_value_dup_string (value);
      break;
    case PROP_SERVE_PATH:
      g_free (self->serve_path);
      self->serve_path = g_value_dup_string (value);
      break;
    case PROP_RELIABLE:
      self->reliable = g_value_get_boolean (value);
      break;
    default:
      break;
  }

  GST_OBJECT_UNLOCK (self);
}

static void
gst_rr_browser_sink_get_property (
    GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
  GstRrBrowserSink *self = GST_RR_BROWSER_SINK (object);

  /* Silence unused parameters */
  (void)pspec;

  GST_OBJECT_LOCK (self);

  switch (prop_id) {
    case PROP_PORT:
      g_value_set_uint (value, self->port);
      break;
    case PROP_ADDRESS:
      g_value_set_string (value, self->address);
      break;
    case PROP_ENDPOINT:
      g_value_set_string (value, self->endpoint);
      break;
    case PROP_RELIABLE:
      g_value_set_boolean (value, self->reliable);
      break;
    case PROP_SERVE_PATH:
      g_value_set_string (value, self->serve_path);
      break;
    default:
      break;
  }

  GST_OBJECT_UNLOCK (self);
}

static void
gst_rr_browser_sink_finalize (GObject *object)
{
  GstRrBrowserSink *self = GST_RR_BROWSER_SINK (object);
  GST_INFO_OBJECT (self, "Cleaning up...");

  g_mutex_clear (&self->gather_mutex);
  g_cond_clear (&self->gather_cond);
  g_mutex_clear (&self->request_mutex);

  g_clear_pointer (&self->address, g_free);
  g_clear_pointer (&self->endpoint, g_free);
  g_clear_pointer (&self->serve_path, g_free);
  self->port = 0;

  G_OBJECT_CLASS (gst_rr_browser_sink_parent_class)->finalize (object);
}

static gboolean
gst_rr_browser_sink_start (GstRrBrowserSink *self)
{
  gboolean ret = FALSE;

  g_return_val_if_fail (self, FALSE);

  gst_rr_browser_sink_install_block_probe (self);

  if (!gst_rr_browser_sink_server_start (self)) {
    goto error;
  }

  ret = TRUE;
  goto out;

error:
  gst_rr_browser_sink_remove_block_probe (self);

out:
  return ret;
}
static gboolean
gst_rr_browser_sink_stop (GstRrBrowserSink *self)
{
  g_return_val_if_fail (self, FALSE);

  gst_rr_browser_sink_destroy_agent (self);
  gst_rr_browser_sink_destroy_bin (self);
  gst_rr_browser_sink_server_stop (self);
  gst_rr_browser_sink_remove_block_probe (self);

  return TRUE;
}

static GstStateChangeReturn
gst_rr_browser_sink_change_state (
    GstElement *element, GstStateChange transition)
{
  GstRrBrowserSink *self = GST_RR_BROWSER_SINK (element);
  GstStateChangeReturn ret = GST_STATE_CHANGE_FAILURE;

  switch (transition) {
    case GST_STATE_CHANGE_NULL_TO_READY:
      if (!gst_rr_browser_sink_start (self)) {
        goto out;
      }
      break;
    default:
      break;
  }

  {
    GstStateChangeReturn bret
        = GST_ELEMENT_CLASS (gst_rr_browser_sink_parent_class)
              ->change_state (element, transition);
    if (G_UNLIKELY (bret == GST_STATE_CHANGE_FAILURE)) {
      goto out;
    }
  }

  switch (transition) {
    case GST_STATE_CHANGE_READY_TO_NULL:
      gst_rr_browser_sink_stop (self);
      break;
    default:
      break;
  }

  ret = GST_STATE_CHANGE_SUCCESS;

out:
  return ret;
}

static void
gst_rr_browser_sink_wait_for_candidates (GstRrBrowserSink *self)
{
  g_return_if_fail (self);
  g_return_if_fail (self->agent);
  g_return_if_fail (self->stream_id > 0);

  GST_DEBUG_OBJECT (self, "Starting candidate gathering...");
  nice_agent_gather_candidates (self->agent, self->stream_id);

  g_mutex_lock (&self->gather_mutex);
  while (!self->candidate_gathering_done) {
    g_cond_wait (&self->gather_cond, &self->gather_mutex);
  }
  g_mutex_unlock (&self->gather_mutex);
  GST_DEBUG_OBJECT (self, "done!");
}

static void
gst_rr_browser_sink_candidate_gathering_done (
    NiceAgent *agent, guint stream_id, GstRrBrowserSink *self)
{
  GST_DEBUG_OBJECT (self, "Finished generating candidates for \"%s\"",
      nice_agent_get_stream_name (agent, stream_id));

  g_mutex_lock (&self->gather_mutex);
  self->candidate_gathering_done = TRUE;
  g_cond_signal (&self->gather_cond);
  g_mutex_unlock (&self->gather_mutex);
}

static void
gst_rr_browser_sink_component_state_changed (NiceAgent *agent, guint stream_id,
    guint component_id, guint state, GstRrBrowserSink *self)
{
  GST_DEBUG_OBJECT (self, "Candidate state changed for \"%s (%d)\": %s",
      nice_agent_get_stream_name (agent, stream_id), component_id,
      nice_component_state_to_string (state));

  if (state == NICE_COMPONENT_STATE_FAILED) {
    GST_ELEMENT_ERROR (
        self, LIBRARY, FAILED, ("ICE agent failed failed"), (NULL));
  }
}

static const gchar *
gst_rr_browser_sink_message_get_method (SoupMsg *msg)
{
#if SOUP_3
  return soup_server_message_get_method (msg);
#else
  return msg->method;
#endif
}

static SoupMessageHeaders *
gst_rr_browser_sink_message_get_response_headers (SoupMsg *msg)
{
#if SOUP_3
  return soup_server_message_get_response_headers (msg);
#else
  return msg->response_headers;
#endif
}

static SoupMessageBody *
gst_rr_browser_sink_message_get_request_body (SoupMsg *msg)
{
#if SOUP_3
  return soup_server_message_get_request_body (msg);
#else
  return msg->request_body;
#endif
}

static void
gst_rr_browser_sink_message_set_response (SoupMsg *msg,
    const char *content_type, SoupMemoryUse use, char *body, gsize length)
{
#if SOUP_3
  soup_server_message_set_response (msg, content_type, use, body, length);
#else
  soup_message_set_response (msg, content_type, use, body, length);
#endif
}

static void
gst_rr_browser_sink_message_set_status (
    SoupMsg *msg, guint status, const char *reason_phrase)
{
#if SOUP_3
  soup_server_message_set_status (msg, status, reason_phrase);
#else
  (void)reason_phrase;
  soup_message_set_status (msg, status);
#endif
}

#if SOUP_3
static void
gst_rr_browser_sink_serve_path (SoupServer *server, SoupServerMessage *msg,
    const char *path, GHashTable *query, GstRrBrowserSink *self)
{
#else
static void
gst_rr_browser_sink_serve_path (SoupServer *server, SoupMsg *msg,
    const char *path, GHashTable *query, SoupClientContext *context,
    GstRrBrowserSink *self)
{
#endif

  const gchar *method = NULL;
  const gchar *retmsg = NULL;
  SoupStatus status = SOUP_STATUS_NONE;
  gchar *relative_path = NULL;
  gchar *full_path = NULL;
  gchar *full_serve_path = NULL;
  gchar *data = NULL;
  gchar *guess = NULL;
  gchar *content_type = NULL;
  gsize len = 0;
  GError *err = NULL;

  /* Silence unused parameters */
  (void)server;
  (void)path;
  (void)query;
  method = gst_rr_browser_sink_message_get_method (msg);

  if (g_strcmp0 (method, "GET")) {
    goto unsupported_method;
  }

  GST_LOG_OBJECT (self, "Browser requested for %s", path);

  if (!g_strcmp0 ("/", path)) {
    path = "/index.html";
  }

  relative_path = g_build_filename (self->active_path, path, NULL);
  full_path = g_canonicalize_filename (relative_path, NULL);
  full_serve_path = g_canonicalize_filename (self->active_path, NULL);
  g_free (relative_path);

  GST_DEBUG_OBJECT (self, "Returning %s", full_path);

  if (!g_str_has_prefix (full_path, full_serve_path)) {
    retmsg = "Attempted to request a file outside the serve path";
    status = SOUP_STATUS_FORBIDDEN;
    goto out;
  }

  if (g_file_test (full_path, G_FILE_TEST_IS_DIR)) {
    retmsg = "Unable to serve directories";
    status = SOUP_STATUS_FORBIDDEN;
    goto out;
  }

  if (!g_file_get_contents (full_path, &data, &len, &err)) {
    if (g_error_matches (err, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
      status = SOUP_STATUS_NOT_FOUND;
      goto read_error;
    } else {
      status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
      goto read_error;
    }
  }

  guess = g_content_type_guess (full_path, (const guchar *)data, len, NULL);
  content_type = guess ? g_content_type_get_mime_type (guess)
                       : g_strdup ("application/octet-stream");

  gst_rr_browser_sink_message_set_response (
      msg, content_type, SOUP_MEMORY_TAKE, data, len);
  g_free (content_type);
  g_free (guess);

  status = SOUP_STATUS_OK;
  goto out;

read_error:
  GST_ERROR_OBJECT (self, "Error reading requested file: %s", err->message);
  g_clear_error (&err);

out:
  if (retmsg) {
    GST_ERROR_OBJECT (self, "%s", retmsg);
  }
  g_free (full_path);
  g_free (full_serve_path);
  gst_rr_browser_sink_message_set_status (msg, status, retmsg);
  return;

unsupported_method:
  gst_rr_browser_sink_message_set_status (
      msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Unsupported method");
}

#if SOUP_3
static void
gst_rr_browser_sink_handle_request (SoupServer *server, SoupServerMessage *msg,
    const char *path, GHashTable *query, GstRrBrowserSink *self)
#else
static void
gst_rr_browser_sink_handle_request (SoupServer *server, SoupMsg *msg,
    const char *path, GHashTable *query, SoupClientContext *context,
    GstRrBrowserSink *self)
#endif
{
  const gchar *method = NULL;
  SoupMessageHeaders *headers = NULL;

  /* Silence unused parameters */
  (void)server;
  (void)path;
  (void)query;

  g_mutex_lock (&self->request_mutex);

  method = gst_rr_browser_sink_message_get_method (msg);

  GST_DEBUG_OBJECT (self, "received %s request", method);

  headers = gst_rr_browser_sink_message_get_response_headers (msg);

  soup_message_headers_append (headers, "Access-Control-Allow-Origin", "*");

  if (!g_strcmp0 (method, "POST")) {
    gchar *local_sdp = NULL;
    SoupMessageBody *body = gst_rr_browser_sink_message_get_request_body (msg);
    const gchar *remote_sdp = body->data;

    GST_DEBUG_OBJECT (self, "Remote SDP:\n%s", remote_sdp);

    soup_message_headers_append (
        headers, "Access-Control-Expose-Headers", "Location");
    soup_message_headers_append (headers, "Location", self->active_endpoint);

    if (!gst_rr_browser_sink_prepare_session (self)) {
      gst_rr_browser_sink_message_set_status (
          msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to prepare stream");
      goto out;
    }

    local_sdp = gst_rr_browser_sink_generate_answer (self, remote_sdp);
    if (local_sdp) {
      gst_rr_browser_sink_message_set_status (msg, SOUP_STATUS_CREATED, NULL);
      gst_rr_browser_sink_message_set_response (msg, "application/sdp",
          SOUP_MEMORY_TAKE, local_sdp, strlen (local_sdp));
    } else {
      gst_rr_browser_sink_message_set_status (
          msg, SOUP_STATUS_NOT_ACCEPTABLE, "Not acceptable");
    }

  } else if (!g_strcmp0 (method, "OPTIONS")) {
    soup_message_headers_append (
        headers, "Access-Control-Allow-Headers", "Accept-Post");
    soup_message_headers_append (
        headers, "Access-Control-Allow-Headers", "Content-Type");
    soup_message_headers_append (
        headers, "Access-Control-Allow-Methods", "POST, OPTIONS, PATCH");
    gst_rr_browser_sink_message_set_status (msg, SOUP_STATUS_NO_CONTENT, NULL);
  } else if (!g_strcmp0 (method, "PATCH")) {
    gst_rr_browser_sink_message_set_status (
        msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Unprocessable Content");
  }

out:
  g_mutex_unlock (&self->request_mutex);
}

static gchar *
gst_rr_browser_sink_generate_answer ( //
    GstRrBrowserSink *self, const gchar *remote_sdp)
{
  gchar *candidate_sdp = NULL;
  gchar *local_ufrag = NULL;
  gchar *local_pwd = NULL;
  gchar *local_sdp = NULL;
  Sdp *parsed = NULL;
  Media *valid_media = NULL;
  Payload *valid_payload = NULL;

  g_return_val_if_fail (self, NULL);
  g_return_val_if_fail (remote_sdp, NULL);

  parsed = sdp_new ();
  sdp_parse (parsed, remote_sdp);
  GST_DEBUG_OBJECT (self, "Parsed SDP:\n%s", sdp_to_string (parsed));

  for (GSList *miter = parsed->medias; miter; miter = g_slist_next (miter)) {
    Media *media = miter->data;
    GHashTableIter iter;
    Payload *payload = NULL;

    g_hash_table_iter_init (&iter, media->payloads);
    while (g_hash_table_iter_next (&iter, NULL, (gpointer *)&payload)) {
      if (media->type == MEDIA_TYPE_VIDEO
          && payload->format == PAYLOAD_FORMAT_H264
          && payload->profile == H264_PROFILE_BASELINE) {
        GST_DEBUG_OBJECT (self, "Found compatible payload: %d", payload->type);
        valid_media = media;
        valid_payload = payload;
        break;
      }
    }
  }

  if (!valid_media || !valid_payload) {
    GST_ERROR_OBJECT (self, "No compatible payload found, unable to stream");
    sdp_free (parsed);
    return NULL;
  }

  gst_rr_browser_sink_wait_for_candidates (self);

  candidate_sdp = create_local_candidate_sdp (self->agent, self->stream_id);

  GST_DEBUG_OBJECT (
      self, "Remote credentials: %s:%s", valid_media->ufrag, valid_media->pwd);

  nice_agent_set_remote_credentials (
      self->agent, self->stream_id, valid_media->ufrag, valid_media->pwd);

  nice_agent_get_local_credentials (
      self->agent, self->stream_id, &local_ufrag, &local_pwd);

  GST_DEBUG_OBJECT (self, "Local credentials: %s:%s", local_ufrag, local_pwd);

  g_object_set (self->payloader, "pt", valid_payload->type, NULL);

  local_sdp
      = g_strdup_printf ("v=0\r\n"
                         "o=- 0 0 IN IP4 127.0.0.1\r\n"
                         "s=RidgeRun GStreamer Browser Sink\r\n"
                         "t=0 0\r\n"
                         "a=group:BUNDLE 0\r\n"
                         "a=msid-semantic: WMS *\r\n"
                         "m=video 9 UDP/TLS/RTP/SAVPF %d\r\n"
                         "c=IN IP4 0.0.0.0\r\n"
                         "a=rtcp:9 IN IP4 0.0.0.0\r\n"
                         "a=ice-ufrag:%s\r\n"
                         "a=ice-pwd:%s\r\n"
                         "a=fingerprint:sha-256 "
                         "11:02:22:08:2C:B6:BA:42:34:48:96:25:38:0D:A0:C0:8B:"
                         "63:E0:13:C9:87:74:61:1C:FA:1C:FC:86:27:EE:40\r\n"
                         "a=setup:passive\r\n"
                         "a=mid:0\r\n"
                         "a=sendonly\r\n"
                         "a=rtcp-mux\r\n"
                         "a=rtcp-rsize\r\n"
                         "a=rtpmap:%d H264/90000\r\n"
                         "a=rtcp-fb:%d nack\r\n"
                         "a=fmtp:%d "
                         "level-asymmetry-allowed=1;packetization-mode=1;"
                         "profile-level-id=42c015\r\n"
                         "%s",
          valid_payload->type, local_ufrag, local_pwd, valid_payload->type,
          valid_payload->type, valid_payload->type, candidate_sdp);
  g_free (local_ufrag);
  g_free (local_pwd);
  g_free (candidate_sdp);
  sdp_free (parsed);

  GST_INFO_OBJECT (self, "Answer SDP\n%s", local_sdp);

  return local_sdp;
}

static GstPadProbeReturn
gst_rr_browser_sink_block_probe (
    GstPad *pad, GstPadProbeInfo *info, gpointer user_data)
{
  (void)pad;
  (void)info;
  (void)user_data;
  return GST_PAD_PROBE_OK;
}

static void
gst_rr_browser_sink_install_block_probe (GstRrBrowserSink *self)
{
  GstPad *sinkpad = NULL;

  g_return_if_fail (self);

  sinkpad = gst_element_get_static_pad (GST_ELEMENT (self), "sink");
  g_return_if_fail (sinkpad);

  if (!self->block_probe_id) {
    self->block_probe_id
        = gst_pad_add_probe (sinkpad, GST_PAD_PROBE_TYPE_BLOCK_DOWNSTREAM,
            gst_rr_browser_sink_block_probe, self, NULL);
  }

  gst_object_unref (sinkpad);
}

static void
gst_rr_browser_sink_remove_block_probe (GstRrBrowserSink *self)
{
  GstPad *sinkpad = NULL;

  g_return_if_fail (self);

  if (0 == self->block_probe_id) {
    return;
  }

  sinkpad = gst_element_get_static_pad (GST_ELEMENT (self), "sink");
  g_return_if_fail (sinkpad);

  gst_pad_remove_probe (sinkpad, self->block_probe_id);
  self->block_probe_id = 0;

  gst_object_unref (sinkpad);
}

static void
gst_rr_browser_sink_destroy_bin (GstRrBrowserSink *self)
{
  GstPad *sinkpad = NULL;

  g_return_if_fail (self);

  if (!self->webrtc) {
    // Not an error, its our first time initializing
    return;
  }

  sinkpad = gst_element_get_static_pad (GST_ELEMENT (self), "sink");
  g_return_if_fail (sinkpad);
  gst_ghost_pad_set_target (GST_GHOST_PAD (sinkpad), NULL);
  gst_object_unref (sinkpad);

  gst_element_set_state (GST_ELEMENT (self->webrtc), GST_STATE_NULL);
  gst_bin_remove (GST_BIN (self), GST_ELEMENT (self->webrtc));

  gst_clear_object (&self->payloader);
  gst_clear_object (&self->webrtc);
}

static gboolean
gst_rr_browser_sink_prepare_session (GstRrBrowserSink *self)
{
  gboolean ret = FALSE;

  g_return_val_if_fail (self, FALSE);

  gst_rr_browser_sink_install_block_probe (self);
  gst_rr_browser_sink_destroy_agent (self);
  gst_rr_browser_sink_destroy_bin (self);

  if (!gst_rr_browser_sink_create_bin (self)) {
    goto out;
  }

  if (!gst_rr_browser_sink_create_agent (self)) {
    goto destroy_bin;
  }

  if (!gst_element_sync_state_with_parent (GST_ELEMENT (self->webrtc))) {
    GST_ELEMENT_ERROR (self, CORE, STATE_CHANGE,
        ("Unable to sync stream bin with parent"), (NULL));
    goto destroy_agent;
  }

  ret = TRUE;
  goto out;

destroy_bin:
  gst_rr_browser_sink_destroy_bin (self);

destroy_agent:
  gst_rr_browser_sink_destroy_agent (self);

out:
  gst_rr_browser_sink_remove_block_probe (self);
  return ret;
}

static gchar *
create_local_candidate_sdp (NiceAgent *agent, guint stream_id)
{
  GSList *candidates = NULL;
  GString *builder = NULL;

  g_return_val_if_fail (agent, NULL);
  g_return_val_if_fail (stream_id > 0, NULL);

  candidates = nice_agent_get_local_candidates (agent, stream_id, 1);
  builder = g_string_new ("");

  for (GSList *node = candidates; node; node = g_slist_next (node)) {
    NiceCandidate *cand = (NiceCandidate *)node->data;
    gchar *scand = nice_agent_generate_local_candidate_sdp (agent, cand);
    g_string_append_printf (builder, "%s\r\n", scand);
    g_free (scand);
  }
  g_slist_free (candidates);

  return g_string_free (builder, FALSE);
}

static gboolean
plugin_init (GstPlugin *plugin)
{
  return gst_element_register (
      plugin, "rrbrowsersink", GST_RANK_NONE, GST_RR_TYPE_BROWSER_SINK);
}

GST_PLUGIN_DEFINE (GST_VERSION_MAJOR, GST_VERSION_MINOR, rrbrowsersink,
    "RidgeRun Browser Sink", plugin_init, VERSION, GST_LICENSE_UNKNOWN,
    "RidgeRun", "https://ridgerun.com")

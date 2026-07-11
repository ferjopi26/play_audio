#ifndef AUDIO_PLAYLIST_H
#define AUDIO_PLAYLIST_H

#include <gtk/gtk.h>
#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <stdio.h>

#define WAVEFORM_SAMPLES 120

typedef struct {
    GstElement *pipeline;
    GtkWidget *play_button;
    GtkWidget *slider;
    GtkWidget *volume_slider;
    GtkWidget *mute_button;        // Novo: Botão de mudo
    GtkWidget *title_label;
    GtkWidget *artist_label;
    GtkWidget *time_label;         // Novo: Exibe o tempo formatado
    GtkWidget *drawing_area;       // Novo: Área de desenho Cairo
    GtkStringList *playlist_model; // Novo: Armazena os caminhos/URIs das músicas
    GtkSelectionModel *selection_model; // Novo: Controla o item selecionado
    gboolean is_playing;
    gboolean is_seeking;
    gint current_index;            // Novo: Índice da música atual
    gdouble last_volume;           // Novo: Guarda o volume antes de mutar

    // Histórico de amplitudes para desenhar a waveform
    float waveform_data[WAVEFORM_SAMPLES];
    int waveform_head;
    GMutex mock_mutex;             // Protege o vetor de áudio entre threads
} AppData;

static void activate(GtkApplication *application, gpointer user_data);
static gboolean on_bus_message(GstBus *bus, GstMessage *msg, gpointer user_data);
static void setup_list_item_cb(GtkListItemFactory *factory, GtkListItem *list_item, gpointer user_data);
static void bind_list_item_cb(GtkListItemFactory *factory, GtkListItem *list_item, gpointer user_data);
static void on_list_item_activated(GtkListView *listview, guint position, gpointer user_data);
static void on_slider_changed(GtkRange *range, gpointer user_data);
static void on_open_clicked(GtkButton *button, gpointer user_data);
static void on_play_clicked(GtkButton *button, gpointer user_data);
static void on_next_clicked(GtkButton *button, gpointer user_data);
static void on_volume_changed(GtkRange *range, gpointer user_data);
static gboolean update_slider(GtkWidget *widget, GdkFrameClock *frame_clock, gpointer user_data);
static void on_file_open_finish(GObject *source_object, GAsyncResult *res, gpointer user_data);
static void play_selected_index(AppData *app, gint index);
static void format_time(gint64 nanoseconds, char *buffer, size_t size);
static void play_next_track(AppData *app);
static void on_mute_toggled(GtkToggleButton *button, gpointer user_data);
static void play_next_track(AppData *app);
static void parse_tags(const GstTagList *tags, const gchar *tag_type, GtkWidget *label, const gchar *prefix);

#endif

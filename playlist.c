#include "playlist.h"

// Callback invocado pelo appsink em uma THREAD DO GSTREAMER sempre que houver áudio
static GstFlowReturn on_new_sample_from_sink(GstAppSink *sink, gpointer user_data)
{
    AppData *app = (AppData *)user_data;
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_OK;

    GstBuffer *buffer = gst_sample_get_buffer(sample);
    GstMapInfo map;

    // Mapeia a memória do buffer de áudio para leitura dos bytes brutos (PCM)
    if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
        g_mutex_lock(&app->mock_mutex);

        // Calcula a amplitude calculando a raiz média quadrada (RMS) rudimentar dos amostrados de 16 bits
        gint16 *samples = (gint16 *)map.data;
        size_t n_samples = map.size / sizeof(gint16);
        double sum = 0;
        
        // Pula amostras para processar mais rápido (stride de 4 em 4)
        size_t count = 0;
        for (size_t i = 0; i < n_samples; i += 4) {
            sum += samples[i] * samples[i];
            count++;
        }
        
        float rms = (count > 0) ? sqrt(sum / count) / 32768.0f : 0.0f;
        if (rms > 1.0f) rms = 1.0f;

        // Adiciona o valor no buffer circular
        app->waveform_data[app->waveform_head] = rms;
        app->waveform_head = (app->waveform_head + 1) % WAVEFORM_SAMPLES;

        g_mutex_unlock(&app->mock_mutex);
        gst_buffer_unmap(buffer, &map);

        // Solicita que o GTK redesenhe a waveform na thread principal de forma assíncrona
        gtk_widget_queue_draw(app->drawing_area);
    }

    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

// Desenha a forma de onda usando a biblioteca gráfica Cairo (GTK4 DrawingArea)
static void on_draw_waveform(GtkDrawingArea *drawing_area, cairo_t *cr, int width, int height, gpointer user_data)
{
    AppData *app = (AppData *)user_data;

    // Fundo preto suave
    cairo_set_source_rgb(cr, 0.08, 0.08, 0.1);
    cairo_paint(cr);

    g_mutex_lock(&app->mock_mutex);

    double spacing = (double)width / WAVEFORM_SAMPLES;
    cairo_set_line_width(cr, spacing * 0.7);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

    // Gradiente vertical para dar efeito visual moderno (Azul para Ciano)
    cairo_pattern_t *pat = cairo_pattern_create_linear(0.0, 0.0, 0.0, height);
    cairo_pattern_add_color_stop_rgb(pat, 0.0, 0.0, 0.9, 1.0); // Ciano no topo
    cairo_pattern_add_color_stop_rgb(pat, 1.0, 0.2, 0.4, 1.0); // Azul/Roxo na base
    cairo_set_source(cr, pat);

    int idx = app->waveform_head;
    for (int i = 0; i < WAVEFORM_SAMPLES; i++) {
        float amplitude = app->waveform_data[idx];
        idx = (idx + 1) % WAVEFORM_SAMPLES;

        double x = i * spacing + (spacing / 2.0);
        double bar_height = amplitude * (height * 0.85); // Deixa margem nas bordas
        if (bar_height < 3.0) bar_height = 3.0;        // Altura mínima visual

        double y1 = (height / 2.0) - (bar_height / 2.0);
        double y2 = (height / 2.0) + (bar_height / 2.0);

        cairo_move_to(cr, x, y1);
        cairo_line_to(cr, x, y2);
    }

    cairo_stroke(cr);
    cairo_pattern_destroy(pat);
    g_mutex_unlock(&app->mock_mutex);
}

static gboolean on_bus_message(GstBus *bus, GstMessage *msg, gpointer user_data)
{
    AppData *app = (AppData *)user_data;
    switch (GST_MESSAGE_TYPE(msg))
    {
        case GST_MESSAGE_TAG:
        {
            GstTagList *tags = NULL;
            gst_message_parse_tag(msg, &tags);
            if (tags)
            {
                parse_tags(tags, GST_TAG_TITLE, app->title_label, "Título: ");
                parse_tags(tags, GST_TAG_ARTIST, app->artist_label, "Artista: ");
                gst_tag_list_unref(tags);
            }
            break;
        }
        case GST_MESSAGE_EOS:
            // Quando a faixa termina, avança para a próxima da lista automaticamente
            play_next_track(app);
            break;
        case GST_MESSAGE_ERROR:
        {
            GError *err;
            gst_message_parse_error(msg, &err, NULL);
            g_printerr("Erro GStreamer: %s\n", err->message);
            g_error_free(err);
            break;
        }
        default: break;
    }
    return TRUE;
}

static void parse_tags(const GstTagList *tags, const gchar *tag_type, GtkWidget *label, const gchar *prefix)
{
    gchar *value = NULL;
    if (gst_tag_list_get_string(tags, tag_type, &value))
    {
        gchar *text = g_strdup_printf("%s%s", prefix, value);
        gtk_label_set_text(GTK_LABEL(label), text);
        g_free(text);
        g_free(value);
    }
}

static void setup_list_item_cb(GtkListItemFactory *factory, GtkListItem *list_item, gpointer user_data)
{
    GtkWidget *label = gtk_label_new(NULL);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_list_item_set_child(list_item, label);
}

static void bind_list_item_cb(GtkListItemFactory *factory, GtkListItem *list_item, gpointer user_data)
{
    GtkWidget *label = gtk_list_item_get_child(list_item);
    GtkStringObject *string_obj = GTK_STRING_OBJECT(gtk_list_item_get_item(list_item));
    const gchar *uri = gtk_string_object_get_string(string_obj);
    
    gchar *filename = g_path_get_basename(uri);

    gchar *clean_name = g_uri_unescape_string(filename, NULL);
    
    if (clean_name)
    {
        gtk_label_set_text(GTK_LABEL(label), clean_name);
        g_free(clean_name);
    }
    else
    {
        gtk_label_set_text(GTK_LABEL(label), filename);
    }

    g_free(filename);
    
}

static void on_list_item_activated(GtkListView *listview, guint position, gpointer user_data)
{
    play_selected_index((AppData *)user_data, (gint)position);
}

static void on_slider_changed(GtkRange *range, gpointer user_data)
{
    AppData *app = (AppData *)user_data;
    gdouble value = gtk_range_get_value(range);
    gst_element_seek_simple(app->pipeline, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT, (gint64)(value * GST_SECOND));
}

static void on_open_clicked(GtkButton *button, gpointer user_data)
{
    GtkFileFilter* filter;
    GListStore* store = g_list_store_new (GTK_TYPE_FILE_FILTER);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/*");
    gtk_file_filter_set_name (filter, "Todas os áudios");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/mp3");
    gtk_file_filter_set_name (filter, "Áudio mp3");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/wav");
    gtk_file_filter_set_name (filter, "Áudio wav");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/ogg");
    gtk_file_filter_set_name (filter, "Áudio Ogg Vorbis");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/aac");
    gtk_file_filter_set_name (filter, "Áudio aac");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/flac");
    gtk_file_filter_set_name (filter, "Áudio flac");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/wma");
    gtk_file_filter_set_name (filter, "Áudio wma");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/pcm");
    gtk_file_filter_set_name (filter, "Áudio pcm");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/aiff");
    gtk_file_filter_set_name (filter, "Áudio aiff");
    g_list_store_append(store, filter);

    filter = gtk_file_filter_new ();
    gtk_file_filter_add_mime_type (filter, "audio/m4a");
    gtk_file_filter_set_name (filter, "Áudio m4a");
    g_list_store_append(store, filter);

    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Adicionar Áudios à Lista");
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(store));
    gtk_file_dialog_open_multiple(dialog, GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(button))), NULL, on_file_open_finish, user_data);
    g_object_unref(dialog);
}

static void on_file_open_finish(GObject *source_object, GAsyncResult *res, gpointer user_data)
{
    GtkFileDialog *dialog = GTK_FILE_DIALOG(source_object);
    AppData *app = (AppData *)user_data;
    GError *error = NULL;
    GListModel *files = gtk_file_dialog_open_multiple_finish(dialog, res, &error);

    if (files)
    {
        //app->current_index = -1;
        //gtk_string_list_splice(GTK_STRING_LIST(app->playlist_model), 0, g_list_model_get_n_items(G_LIST_MODEL(app->playlist_model)), NULL);
        guint n_items = g_list_model_get_n_items(files);

        for (guint i = 0; i < n_items; i++)
        {
            GFile *file = g_list_model_get_item(files, i);
            gchar *uri = g_file_get_uri(file);
            gtk_string_list_append(app->playlist_model, uri);
            g_free(uri);
            g_object_unref(file);
        }

        g_object_unref(files);
        gtk_selection_model_select_item(app->selection_model, 0, TRUE);
        play_selected_index(app, 0);
    }
}

static void play_selected_index(AppData *app, gint index)
{
    guint total = g_list_model_get_n_items(G_LIST_MODEL(app->playlist_model));
    if (index < 0 || index >= (gint)total) return;

    app->current_index = index;
    const gchar *uri = gtk_string_list_get_string(app->playlist_model, index);

    gst_element_set_state(app->pipeline, GST_STATE_READY);
    g_object_set(app->pipeline, "uri", uri, NULL);

    gchar *filename = g_path_get_basename(uri);
    gchar *clean_name = g_uri_unescape_string(filename, NULL);
    
    if (clean_name)
    {
        gtk_label_set_text(GTK_LABEL(app->title_label), clean_name);
        g_free(clean_name);
    }
    else
    {
        gtk_label_set_text(GTK_LABEL(app->title_label), filename);
    }
    g_free(filename);
    
    gtk_label_set_text(GTK_LABEL(app->artist_label), "Artista: Desconhecido");
    gtk_range_set_value(GTK_RANGE(app->slider), 0);
    gtk_label_set_text(GTK_LABEL(app->time_label), "00:00 / 00:00");

    gst_element_set_state(app->pipeline, GST_STATE_PLAYING);
    gtk_button_set_label(GTK_BUTTON(app->play_button), "Pause");
    gtk_button_set_icon_name(GTK_BUTTON(app->play_button), "media-playback-pause-symbolic");
    app->is_playing = TRUE;

}

static void on_play_clicked(GtkButton *button, gpointer user_data)
{
    AppData *app = (AppData *)user_data;
    if (g_list_model_get_n_items(G_LIST_MODEL(app->playlist_model)) == 0) return;

    if (app->is_playing)
    {
        gst_element_set_state(app->pipeline, GST_STATE_PAUSED);
        gtk_button_set_icon_name(button, "media-playback-start-symbolic");
        app->is_playing = FALSE;
    }
    else
    {
        if (app->current_index == -1) {
            play_selected_index(app, 0);
        } else {
            gst_element_set_state(app->pipeline, GST_STATE_PLAYING);
            gtk_button_set_icon_name(button, "media-playback-pause-symbolic");
            app->is_playing = TRUE;
        }
    }
}

static void on_next_clicked(GtkButton *button, gpointer user_data)
{
    play_next_track((AppData *)user_data);
}

static void on_volume_changed(GtkRange *range, gpointer user_data)
{
    g_object_set(((AppData *)user_data)->pipeline, "volume", gtk_range_get_value(range), NULL);
}

static gboolean update_slider(GtkWidget *widget, GdkFrameClock *frame_clock, gpointer user_data)
{
    AppData *app = (AppData *)user_data;
    if (app->is_seeking || !app->is_playing) return G_SOURCE_CONTINUE;

    gint64 current = -1;
    gint64 duration = -1;

    if (gst_element_query_position(app->pipeline, GST_FORMAT_TIME, &current) &&
        gst_element_query_duration(app->pipeline, GST_FORMAT_TIME, &duration)) {
        
        if (duration > 0)
        {
            g_signal_handlers_block_by_func(app->slider, G_CALLBACK(on_slider_changed), app);
            gtk_range_set_range(GTK_RANGE(app->slider), 0, (gdouble)duration / GST_SECOND);
            gtk_range_set_value(GTK_RANGE(app->slider), (gdouble)current / GST_SECOND);
            g_signal_handlers_unblock_by_func(app->slider, G_CALLBACK(on_slider_changed), app);

            // Formata e exibe "Atual / Total"
            char buf_curr[16], buf_dur[16], final_text[40];
            format_time(current, buf_curr, sizeof(buf_curr));
            format_time(duration, buf_dur, sizeof(buf_dur));
            g_snprintf(final_text, sizeof(final_text), "%s / %s", buf_curr, buf_dur);
            gtk_label_set_text(GTK_LABEL(app->time_label), final_text);
        }
    }
    return G_SOURCE_CONTINUE;
}

static void format_time(gint64 nanoseconds, char *buffer, size_t size)
{
    if (nanoseconds < 0)
    {
        g_snprintf(buffer, size, "00:00");
        return;
    }

    gint64 total_seconds = nanoseconds / GST_SECOND;
    gint64 minutes = total_seconds / 60;
    gint64 seconds = total_seconds % 60;
    g_snprintf(buffer, size, "%02" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT, minutes, seconds);
}

static void play_next_track(AppData *app)
{
    guint total = g_list_model_get_n_items(G_LIST_MODEL(app->playlist_model));
    if (total == 0) return;

    gint next_index = app->current_index + 1;
    if (next_index >= (gint)total)
    {
        next_index = 0; // Retorna ao início (Loop da playlist)
    }
    
    // Atualiza a seleção visual na interface e toca
    gtk_selection_model_select_item(app->selection_model, next_index, TRUE);
    play_selected_index(app, next_index);
}

static void on_mute_toggled(GtkToggleButton *button, gpointer user_data)
{
    AppData *app = (AppData *)user_data;
    gboolean is_muted = gtk_toggle_button_get_active(button);

    g_signal_handlers_block_by_func(app->volume_slider, G_CALLBACK(on_volume_changed), app);

    if (is_muted)
    {
        app->last_volume = gtk_range_get_value(GTK_RANGE(app->volume_slider));
        g_object_set(app->pipeline, "mute", TRUE, NULL);
        gtk_range_set_value(GTK_RANGE(app->volume_slider), 0.0);
        gtk_button_set_icon_name(GTK_BUTTON(button), "audio-volume-muted-symbolic");
    }
    else
    {
        g_object_set(app->pipeline, "mute", FALSE, NULL);
        // Se o volume anterior era zero, restaura para um padrão auditável (0.5)
        gdouble restore_vol = (app->last_volume > 0.0) ? app->last_volume : 0.5;
        g_object_set(app->pipeline, "volume", restore_vol, NULL);
        gtk_range_set_value(GTK_RANGE(app->volume_slider), restore_vol);
        gtk_button_set_icon_name(GTK_BUTTON(button), "audio-volume-high-symbolic");
    }
    g_signal_handlers_unblock_by_func(app->volume_slider, G_CALLBACK(on_volume_changed), app);
}

static void activate(GtkApplication *application, gpointer user_data)
{
    AppData *app = (AppData *)user_data;
    GtkWidget *window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(window), "Áudio Player");
    gtk_window_set_default_size(GTK_WINDOW(window), 1280, 720);
    
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_window_set_child(GTK_WINDOW(window), paned);
    
    // LADO ESQUERDO: Lista de reprodução
    GtkWidget *playlist_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_widget_set_size_request(playlist_box, 220, -1);
    GtkWidget *scroll_win = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll_win, TRUE);
    
    app->playlist_model = gtk_string_list_new(NULL);
    app->selection_model = GTK_SELECTION_MODEL(gtk_single_selection_new(G_LIST_MODEL(app->playlist_model)));
    
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(setup_list_item_cb), NULL);
    g_signal_connect(factory, "bind", G_CALLBACK(bind_list_item_cb), NULL);
    
    GtkWidget *list_view = gtk_list_view_new(app->selection_model, factory);
    g_signal_connect(list_view, "activate", G_CALLBACK(on_list_item_activated), app);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll_win), list_view);
    
    gtk_box_append(GTK_BOX(playlist_box), scroll_win);
    gtk_paned_set_start_child(GTK_PANED(paned), playlist_box);
    
    // LADO DIREITO: Painel de Controle e Metadados
    GtkWidget *right_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 15);
    gtk_widget_set_margin_start(right_box, 15);
    gtk_widget_set_hexpand(right_box, TRUE);
    
    app->title_label = gtk_label_new("Nenhuma música carregada");
    gtk_label_set_wrap(GTK_LABEL(app->title_label), TRUE);
    gtk_box_append(GTK_BOX(right_box), app->title_label);
    
    app->artist_label = gtk_label_new("Artista: Desconhecido");
    gtk_box_append(GTK_BOX(right_box), app->artist_label);

    app->drawing_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(app->drawing_area, -1, 100); // Altura fixa de 100px
    gtk_widget_set_vexpand(app->drawing_area, FALSE);
    gtk_widget_set_margin_end (app->drawing_area, 5);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(app->drawing_area), on_draw_waveform, app, NULL);
    gtk_box_append(GTK_BOX(right_box), app->drawing_area);
    
    // Barra de Progresso + Tempo formatado
    GtkWidget *progress_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    app->slider = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 1);
    gtk_scale_set_draw_value(GTK_SCALE(app->slider), FALSE);
    g_signal_connect(app->slider, "value-changed", G_CALLBACK(on_slider_changed), app);
    
    app->time_label = gtk_label_new("00:00 / 00:00");
    gtk_widget_set_halign(app->time_label, GTK_ALIGN_END);
    gtk_widget_set_margin_end (app->time_label, 5);
    gtk_box_append(GTK_BOX(progress_box), app->slider);
    gtk_box_append(GTK_BOX(progress_box), app->time_label);
    gtk_box_append(GTK_BOX(right_box), progress_box);
    
    // Seção de Volume Ajustada (Botão de Mudo + Slider)
    GtkWidget *vol_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_widget_set_halign(vol_box, GTK_ALIGN_CENTER);
    
    app->mute_button = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(app->mute_button), "audio-volume-high-symbolic");
    g_signal_connect(app->mute_button, "toggled", G_CALLBACK(on_mute_toggled), app);
    gtk_widget_set_tooltip_text (app->mute_button, "Mute");
    
    app->volume_slider = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.05);
    gtk_widget_set_size_request(app->volume_slider, 120, -1);
    gtk_range_set_value(GTK_RANGE(app->volume_slider), 1.0);
    g_signal_connect(app->volume_slider, "value-changed", G_CALLBACK(on_volume_changed), app);
    gtk_box_append(GTK_BOX(vol_box), app->mute_button);
    gtk_box_append(GTK_BOX(vol_box), app->volume_slider);
    
    // Botões de mídia principais
    GtkWidget *btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_halign(btn_box, GTK_ALIGN_CENTER);
    
    GtkWidget *open_btn = gtk_button_new_from_icon_name("list-add-symbolic");
    gtk_widget_set_tooltip_text (open_btn, "Abrir Áudio");
    g_signal_connect(open_btn, "clicked", G_CALLBACK(on_open_clicked), app);

    app->play_button = gtk_button_new_with_label("Play");
    gtk_button_set_icon_name (GTK_BUTTON(app->play_button), "media-playback-start-symbolic");
    g_signal_connect(app->play_button, "clicked", G_CALLBACK(on_play_clicked), app);
    
    GtkWidget *next_btn = gtk_button_new_from_icon_name("media-skip-forward-symbolic");
    gtk_widget_set_tooltip_text (next_btn, "Avançar");
    g_signal_connect(next_btn, "clicked", G_CALLBACK(on_next_clicked), app);
    
    gtk_box_append(GTK_BOX(btn_box), open_btn);
    gtk_box_append(GTK_BOX(btn_box), app->play_button);
    gtk_box_append(GTK_BOX(btn_box), next_btn);
    gtk_box_append(GTK_BOX(right_box), btn_box);
    gtk_box_append(GTK_BOX(right_box), vol_box);
    gtk_paned_set_end_child(GTK_PANED(paned), right_box);
    gtk_widget_add_tick_callback(window, update_slider, app, NULL);
    
    gtk_window_present(GTK_WINDOW(window));
    
}

int main(int argc, char **argv)
{
    gst_init(&argc, &argv);
    AppData app = {.current_index = -1, .is_playing = FALSE, .last_volume = 1.0, .waveform_head = 0};
    g_mutex_init(&app.mock_mutex);
    memset(app.waveform_data, 0, sizeof(app.waveform_data));

    app.pipeline = gst_element_factory_make("playbin", "audio-player");
    if (!app.pipeline) {
        g_printerr("Erro ao criar o playbin.\n");
        return -1;
    }

    // 1. Cria os elementos para duplicar o áudio
    GstElement *audio_bin = gst_bin_new("audio-visualizer-bin");
    GstElement *tee = gst_element_factory_make("tee", "audio-tee");
    GstElement *queue_audio = gst_element_factory_make("queue", "queue-audio");
    GstElement *queue_vis = gst_element_factory_make("queue", "queue-vis");
    GstElement *audio_out = gst_element_factory_make("autoaudiosink", "system-audio-sink");
    GstElement *appsink = gst_element_factory_make("appsink", "visualizer-sink");

    if (!audio_bin || !tee || !queue_audio || !queue_vis || !audio_out || !appsink) {
        g_printerr("Erro ao criar elementos do sub-pipeline de áudio.\n");
        return -1;
    }

    // 2. Configura o appsink da Waveform (Idêntico ao anterior)
    GstCaps *caps = gst_caps_from_string("audio/x-raw, format=S16LE, channels=2");
    gst_app_sink_set_caps(GST_APP_SINK(appsink), caps);
    gst_caps_unref(caps);
    g_object_set(appsink, "emit-signals", TRUE, "sync", TRUE, NULL);
    g_signal_connect(appsink, "new-sample", G_CALLBACK(on_new_sample_from_sink), &app);

    // 3. Adiciona os elementos dentro do container (Bin)
    gst_bin_add_many(GST_BIN(audio_bin), tee, queue_audio, audio_out, queue_vis, appsink, NULL);

    // 4. Vincula as duas ramificações independentes
    // Via 1: Tee -> Queue Audio -> Alto-falante do Sistema
    if (!gst_element_link_many(queue_audio, audio_out, NULL)) return -1;
    // Via 2: Tee -> Queue Vis -> Appsink da Waveform
    if (!gst_element_link_many(queue_vis, appsink, NULL)) return -1;

    // 5. Conecta manualmente o divisor "Tee" às suas respectivas ramificações (Pads)
    GstPad *tee_audio_pad = gst_element_request_pad_simple(tee, "src_%u");
    GstPad *queue_audio_pad = gst_element_get_static_pad(queue_audio, "sink");
    gst_pad_link(tee_audio_pad, queue_audio_pad);
    gst_object_unref(queue_audio_pad);
    gst_object_unref(tee_audio_pad);

    GstPad *tee_vis_pad = gst_element_request_pad_simple(tee, "src_%u");
    GstPad *queue_vis_pad = gst_element_get_static_pad(queue_vis, "sink");
    gst_pad_link(tee_vis_pad, queue_vis_pad);
    gst_object_unref(queue_vis_pad);
    gst_object_unref(tee_vis_pad);

    // 6. Cria um ponto de entrada (Ghost Pad) no Container para receber o áudio do playbin
    GstPad *tee_sink_pad = gst_element_get_static_pad(tee, "sink");
    GstPad *ghost_pad = gst_ghost_pad_new("sink", tee_sink_pad);
    gst_pad_set_active(ghost_pad, TRUE);
    gst_element_add_pad(audio_bin, ghost_pad);
    gst_object_unref(tee_sink_pad);

    // 7. Define o nosso container customizado como o "audio-sink" do playbin
    g_object_set(app.pipeline, "audio-sink", audio_bin, NULL);

    // Configuração do barramento de mensagens (Bus)
    GstBus *bus = gst_element_get_bus(app.pipeline);
    gst_bus_add_watch(bus, on_bus_message, &app);
    gst_object_unref(bus);

    // Executa a aplicação GTK4
    GtkApplication *gtk_app = gtk_application_new("org.audioplayer", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(gtk_app, "activate", G_CALLBACK(activate), &app);
    int status = g_application_run(G_APPLICATION(gtk_app), argc, argv);
    
    // Liberação de memória
    g_object_unref(gtk_app);
    gst_element_set_state(app.pipeline, GST_STATE_NULL);
    gst_object_unref(app.pipeline);
    g_mutex_clear(&app.mock_mutex);
    return status;

}
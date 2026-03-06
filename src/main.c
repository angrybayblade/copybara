#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/Xfixes.h>
#include <gdk/x11/gdkx.h>
#include <glib.h>
#include <gtk/gtk.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HISTORY_SIZE 9

Display *dpy;
Window root;
Atom clipboard_atom;
Atom utf8_atom;
Atom property_atom;

GtkWidget *window;
GtkWidget *list;

#define KEY_SIZE 32
#define HISTORY_SIZE 9

typedef struct HistoryNode {
  char *key;
  char *value;
  struct HistoryNode *next;
  struct HistoryNode *prev;
} history_node_t;

typedef struct HistoryList {
  history_node_t *head;
  history_node_t *tail;
  int size;
} history_list_t;

history_list_t history_list = {
    .head = NULL,
    .tail = NULL,
    .size = 0,
};

char *generate_key(char *value) {
  char *key = malloc(KEY_SIZE);
  char c;
  int i = 0;
  while ((c = *value++)) {
    if (c == '\n' || c == '\r' || c == '\t' || c == ' ')
      continue;

    key[i] = c;
    i++;
    if (i >= KEY_SIZE - 4)
      break;
  }

  if (i == 0)
    return NULL;

  if (i > KEY_SIZE - 3) {
    key[i] = '.';
    key[i + 1] = '.';
    key[i + 2] = '.';
  }

  key[i + 3] = '\0';
  return key;
}

void add_history_node(char *value) {
  if (!value)
    return;

  if (!g_utf8_validate(value, strlen(value), NULL))
    return;

  char *key = generate_key(value);
  if (!key)
    return;

  history_node_t *node = malloc(sizeof(history_node_t));
  node->key = key;
  node->value = value;
  node->next = NULL;
  node->prev = NULL;

  if (history_list.head == NULL) {
    history_list.head = node;
    history_list.tail = node;
    return;
  }

  history_list.head->prev = node;
  node->next = history_list.head;
  history_list.head = node;
  history_list.size++;
  if (history_list.size <= HISTORY_SIZE - 1)
    return;

  history_node_t *old_tail = history_list.tail;
  history_list.tail = old_tail->prev;
  history_list.tail->next = NULL;
  free(old_tail->value);
  free(old_tail);
}

void paste_text(const char *text) {
  GdkDisplay *display = gdk_display_get_default();
  GdkClipboard *clipboard = gdk_display_get_clipboard(display);

  gdk_clipboard_set_text(clipboard, text);
  KeyCode ctrl = XKeysymToKeycode(dpy, XStringToKeysym("Control_L"));
  KeyCode v = XKeysymToKeycode(dpy, XStringToKeysym("v"));

  XTestFakeKeyEvent(dpy, ctrl, True, 0);
  XTestFakeKeyEvent(dpy, v, True, 0);
  XTestFakeKeyEvent(dpy, v, False, 0);
  XTestFakeKeyEvent(dpy, ctrl, False, 0);
  XFlush(dpy);
}

void refresh_list() {
  GtkWidget *child;
  while ((child = gtk_widget_get_first_child(list)) != NULL)
    gtk_list_box_remove(GTK_LIST_BOX(list), child);

  int index = 1;
  history_node_t *current = history_list.head;
  while (current != NULL) {
    // create label with index and key
    char label[KEY_SIZE + 3];
    sprintf(label, "%d: %s", index, current->key);

    // create button with index
    GtkWidget *row = gtk_label_new(label);
    gtk_widget_set_halign(row, GTK_ALIGN_START);
    gtk_label_set_xalign(GTK_LABEL(row), 0.0);
    gtk_list_box_append(GTK_LIST_BOX(list), row);

    // add padding to the row
    gtk_widget_set_margin_start(row, 12); // left padding
    gtk_widget_set_margin_top(row, 8);

    // move pointer
    current = current->next;
    index++;
  }
  gtk_widget_show(list);
}

void show_popup() {
  refresh_list();
  gtk_window_present(GTK_WINDOW(window));
}

gboolean hide_popup() {
  gtk_widget_hide(window);
  return TRUE;
};

void setup_hotkey() {
  KeyCode d = XKeysymToKeycode(dpy, XStringToKeysym("d"));

  /* Ctrl + D */
  XGrabKey(dpy, d, ControlMask, root, True, GrabModeAsync, GrabModeAsync);

  /* Ctrl + D with CapsLock */
  XGrabKey(dpy, d, ControlMask | LockMask, root, True, GrabModeAsync,
           GrabModeAsync);

  /* Ctrl + D with NumLock */
  XGrabKey(dpy, d, ControlMask | Mod2Mask, root, True, GrabModeAsync,
           GrabModeAsync);
}

char *get_latest_clipboard_value(Display *display) {
  Window window = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0,
                                      1, 1, 0, 0, 0);

  Atom clipboard = XInternAtom(display, "CLIPBOARD", False);
  Atom utf8 = XInternAtom(display, "UTF8_STRING", False);
  Atom property = XInternAtom(display, "XSEL_DATA", False);

  /* request clipboard contents */
  XEvent event;
  XConvertSelection(display, clipboard, utf8, property, window, CurrentTime);
  XNextEvent(display, &event);
  if (event.type != SelectionNotify)
    return NULL;

  if (event.xselection.property == None)
    return NULL;

  Atom type;
  int format;
  unsigned long len, bytes_left;
  unsigned char *data = NULL;
  XGetWindowProperty(display, window, property, 0, (~0L), False,
                     AnyPropertyType, &type, &format, &len, &bytes_left, &data);

  if (!data)
    return NULL;

  char *result = (char *)malloc(len + 1);
  memcpy(result, data, len);
  result[len] = '\0';

  XFree(data);
  return result;
}

gboolean poll_x11(gpointer data) {
  int event_base, error_base;
  XFixesQueryExtension(dpy, &event_base, &error_base);
  XFixesSelectSelectionInput(dpy, root, clipboard_atom,
                             XFixesSetSelectionOwnerNotifyMask |
                                 XFixesSelectionWindowDestroyNotifyMask |
                                 XFixesSelectionClientCloseNotifyMask);

  while (XPending(dpy)) {
    XEvent event;
    XNextEvent(dpy, &event);
    if (event.type == event_base + XFixesSelectionNotify)
      if ((data = get_latest_clipboard_value(dpy))) {
        add_history_node(data);
        refresh_list();
      }

    if (event.type == KeyPress) {
      XKeyEvent *key = (XKeyEvent *)&event;
      KeySym sym = XLookupKeysym(key, 0);
      if ((key->state & ControlMask) && sym == XK_d) {
        show_popup();
      }
    }
  }
  return TRUE;
}

gboolean key_pressed(GtkEventControllerKey *controller, guint keyval,
                     guint keycode, GdkModifierType state, gpointer data) {

  if (keyval == XK_Escape)
    return hide_popup();

  if (keycode < 10 && keycode > 18)
    TRUE;

  int index = keycode - 10;
  if (index < 0 || index > history_list.size)
    return TRUE;

  // hide popup so focus is not on the popup
  hide_popup();

  // paste text
  history_node_t *current = history_list.head;
  for (int i = 0; i < index; i++)
    current = current->next;

  paste_text(current->value);
  return TRUE;
}

static void activate(GtkApplication *app, gpointer data) {
  // setup style sheet
  GtkCssProvider *provider = gtk_css_provider_new();
  gtk_css_provider_load_from_data(provider, "window { border-radius: 3px; }",
                                  -1);

  gtk_style_context_add_provider_for_display(
      gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
      GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

  // create window
  window = gtk_application_window_new(app);

  /* add header bar */
  GtkWidget *header = gtk_header_bar_new();
  gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header),
                                  gtk_label_new("Copybara"));
  gtk_window_set_titlebar(GTK_WINDOW(window), header);
  gtk_header_bar_set_show_title_buttons(GTK_HEADER_BAR(header), FALSE);

  /* set window size */
  gtk_window_set_default_size(GTK_WINDOW(window), 270, 320);

  /* optional: prevent resizing */
  gtk_window_set_resizable(GTK_WINDOW(window), FALSE);

  /* add list box */
  list = gtk_list_box_new();
  gtk_window_set_child(GTK_WINDOW(window), list);

  /* add event controller */
  GtkEventController *controller = gtk_event_controller_key_new();
  g_signal_connect(controller, "key-pressed", G_CALLBACK(key_pressed), NULL);
  gtk_widget_add_controller(window, controller);

  // hide window by defaultvvv
  gtk_widget_hide(window);
  // gtk_widget_show(window);
}

int main(int argc, char **argv) {
  // setup X11
  dpy = XOpenDisplay(NULL);
  root = DefaultRootWindow(dpy);
  clipboard_atom = XInternAtom(dpy, "CLIPBOARD", False);
  utf8_atom = XInternAtom(dpy, "UTF8_STRING", False);
  property_atom = XInternAtom(dpy, "XSEL_DATA", False);

  int event_base, error_base;
  setup_hotkey();
  XFixesQueryExtension(dpy, &event_base, &error_base);
  XFixesSelectSelectionInput(dpy, root, clipboard_atom,
                             XFixesSetSelectionOwnerNotifyMask);

  // setup GTK
  GtkApplication *app =
      gtk_application_new("clipboard.manager", G_APPLICATION_FLAGS_NONE);

  g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
  g_timeout_add(50, poll_x11, NULL);

  int status = g_application_run(G_APPLICATION(app), argc, argv);
  g_object_unref(app);
  return status;
}

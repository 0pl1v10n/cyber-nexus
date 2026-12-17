/* UI smoke test: build the real main window and assert that its widget tree
 * is actually mapped. This guards against the GTK3 "window is presented but
 * empty because nobody called gtk_widget_show_all()" regression.
 *
 * Run with a display available (Wayland or X11). The test exits 0 when enough
 * widgets are mapped and 1 otherwise. */

#include <gtk/gtk.h>

#include "cn-theme.h"
#include "cn-window.h"

static guint
count_widgets (GtkWidget *widget, guint *mapped)
{
  guint total = 1;

  if (gtk_widget_get_mapped (widget))
    (*mapped)++;

  if (GTK_IS_CONTAINER (widget))
    {
      GList *children = gtk_container_get_children (GTK_CONTAINER (widget));

      for (GList *item = children; item != NULL; item = item->next)
        total += count_widgets (GTK_WIDGET (item->data), mapped);

      g_list_free (children);
    }

  return total;
}

static gboolean
find_stack (GtkWidget *widget, GtkWidget **stack)
{
  if (GTK_IS_STACK (widget))
    {
      *stack = widget;
      return TRUE;
    }

  if (GTK_IS_CONTAINER (widget))
    {
      GList *children = gtk_container_get_children (GTK_CONTAINER (widget));
      gboolean found = FALSE;

      for (GList *item = children; item != NULL && !found; item = item->next)
        found = find_stack (GTK_WIDGET (item->data), stack);

      g_list_free (children);
      return found;
    }

  return FALSE;
}

static GtkWidget *
find_button_by_label (GtkWidget *widget, const gchar *label)
{
  if (GTK_IS_BUTTON (widget) &&
      g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), label) == 0)
    return widget;

  if (GTK_IS_CONTAINER (widget))
    {
      GList *children = gtk_container_get_children (GTK_CONTAINER (widget));
      GtkWidget *found = NULL;

      for (GList *item = children; item != NULL && !found; item = item->next)
        found = find_button_by_label (GTK_WIDGET (item->data), label);

      g_list_free (children);
      return found;
    }

  return NULL;
}

static guint
count_mapped_widgets_of_type (GtkWidget *widget, GType type)
{
  guint count = 0;

  if (G_TYPE_CHECK_INSTANCE_TYPE (widget, type) &&
      gtk_widget_get_mapped (widget))
    count++;

  if (GTK_IS_CONTAINER (widget))
    {
      GList *children = gtk_container_get_children (GTK_CONTAINER (widget));

      for (GList *item = children; item != NULL; item = item->next)
        count += count_mapped_widgets_of_type (GTK_WIDGET (item->data),
                                               type);

      g_list_free (children);
    }

  return count;
}

static void
check_smoke_expectations (GtkWidget *window)
{
  const gchar *page = g_getenv ("NCPD_SMOKE_PAGE");

  if (page == NULL)
    page = g_getenv ("CN_SMOKE_PAGE");

  if (page == NULL || g_strcmp0 (page, "registry") == 0)
    {
      GtkWidget *load_order = find_button_by_label (
        window, "[ MANAGE LOAD ORDER SEQUENCE ]");

      if (load_order == NULL || !gtk_widget_get_mapped (load_order))
        {
          g_printerr ("UI smoke: FAIL (case-file load-order button missing "
                      "or unmapped)\n");
          exit (1);
        }
    }

  if (g_strcmp0 (page, "updates") == 0)
    {
      GtkWidget *check = find_button_by_label (window, "Check app update");
      GtkWidget *install = find_button_by_label (
        window, "Download & install update");
      GtkWidget *restart = find_button_by_label (window, "Restart NCPD");

      if (check == NULL || !gtk_widget_get_mapped (check))
        {
          g_printerr ("UI smoke: FAIL (Check app update button missing or "
                      "unmapped)\n");
          exit (1);
        }

      if (install == NULL || gtk_widget_get_visible (install))
        {
          g_printerr ("UI smoke: FAIL (update install button should be "
                      "hidden before an update is found)\n");
          exit (1);
        }

      if (restart == NULL || gtk_widget_get_visible (restart))
        {
          g_printerr ("UI smoke: FAIL (restart button should be hidden "
                      "before an update is installed)\n");
          exit (1);
        }

      if (count_mapped_widgets_of_type (window, GTK_TYPE_INFO_BAR) != 0)
        {
          g_printerr ("UI smoke: FAIL (app update info bar should stay "
                      "hidden without an available update)\n");
          exit (1);
        }
    }
}

static gboolean
finish (gpointer user_data)
{
  GtkWidget *window = user_data;
  guint mapped = 0;
  guint total = count_widgets (window, &mapped);

  g_print ("UI smoke: %u/%u widgets mapped\n", mapped, total);
  check_smoke_expectations (window);

  const gchar *image = g_getenv ("NCPD_SMOKE_IMAGE");

  if (image == NULL)
    image = g_getenv ("CN_SMOKE_IMAGE");

  if (image != NULL && gtk_widget_get_realized (window))
    {
      GtkAllocation allocation;
      gtk_widget_get_allocation (window, &allocation);

      cairo_surface_t *surface = cairo_image_surface_create (
        CAIRO_FORMAT_ARGB32, allocation.width, allocation.height);
      cairo_t *cr = cairo_create (surface);

      gtk_widget_draw (window, cr);
      cairo_destroy (cr);

      cairo_status_t status = cairo_surface_write_to_png (surface, image);

      g_print ("UI smoke: render %s (%s)\n", image,
               status == CAIRO_STATUS_SUCCESS ? "ok" : "failed");
      cairo_surface_destroy (surface);
    }

  if (mapped >= 20)
    {
      g_print ("UI smoke: PASS\n");
      exit (0);
    }

  g_printerr ("UI smoke: FAIL (window content is not mapped)\n");
  exit (1);
}

static gboolean
select_page (gpointer user_data)
{
  GtkWidget *window = user_data;
  const gchar *page = g_getenv ("NCPD_SMOKE_PAGE");

  if (page == NULL)
    page = g_getenv ("CN_SMOKE_PAGE");
  GtkWidget *stack = NULL;

  if (page != NULL)
    {
      if (!find_stack (window, &stack))
        {
          g_printerr ("UI smoke: FAIL (no page stack found)\n");
          exit (1);
        }

      /* Screenshots should show the settled page, not a mid-transition
       * frame. The stack transition is irrelevant to smoke coverage. */
      gtk_stack_set_transition_type (GTK_STACK (stack),
                                     GTK_STACK_TRANSITION_TYPE_NONE);

      GtkWidget *child = gtk_stack_get_child_by_name (GTK_STACK (stack),
                                                      page);

      if (child == NULL)
        {
          g_printerr ("UI smoke: FAIL (unknown page '%s')\n", page);
          exit (1);
        }

      gtk_stack_set_visible_child (GTK_STACK (stack), child);
      gtk_widget_queue_resize (window);
    }

  /* Give the asynchronous Store search and lazy page allocation time to
   * settle before rendering. */
  g_timeout_add (2500, finish, window);
  return G_SOURCE_REMOVE;
}

static void
on_activate (GtkApplication *app, gpointer user_data)
{
  (void) user_data;

  GtkWidget *window = cn_window_new (app);

  gtk_window_present (GTK_WINDOW (window));
  g_timeout_add (700, select_page, window);
}

int
main (int argc, char **argv)
{
  gtk_init (&argc, &argv);
  cn_theme_init ();

  GtkApplication *app = gtk_application_new (
    "io.github._0pl1v10n.NCPD.UiSmoke", G_APPLICATION_NON_UNIQUE);

  g_signal_connect (app, "activate", G_CALLBACK (on_activate), NULL);

  int status = g_application_run (G_APPLICATION (app), argc, argv);

  g_object_unref (app);
  cn_theme_shutdown ();
  return status;
}

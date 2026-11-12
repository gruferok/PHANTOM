package app.phantom.mobile.ui.common

/**
 * Pre-truncates a name before it reaches a component that has no `maxLines`/`overflow` of its
 * own (e.g. [app.phantom.mobile.ui.theme.PhButton] — a plain label, no text layout guard).
 * Names in this app can run to thousands of characters (subscriptions and servers alike, spec
 * 10.1); feeding one straight into such a component sizes or lays it out by that text and can
 * make the widget explode. Rows that render through `Text` use `maxLines = 1` +
 * `TextOverflow.Ellipsis` instead — this helper is only for components that can't.
 */
fun String.ellipsized(max: Int): String = if (length <= max) this else take(max) + "…"

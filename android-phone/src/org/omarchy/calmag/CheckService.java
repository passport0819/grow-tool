package org.omarchy.calmag;

import org.qtproject.qt.android.bindings.QtService;

// The app's C++ without its window, for one look at the tent (check() in
// phone.cpp). Qt wants a process of its own for it, which ends with the service.
public final class CheckService extends QtService {}

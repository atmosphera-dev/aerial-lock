import AerialLock.Services as ThemeApi

// The host instantiates this subtype so both legacy root:/ imports and named
// imports can declare the same supplied context with a strong QML type.
ThemeApi.LockContext {
    _authInput: AuthInputState {}
}

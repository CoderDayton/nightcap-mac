// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Keychain and CoreText calls as Mach-O code makes them, built without an SDK.

typedef unsigned long size_t;
extern size_t strlen(const char* text);
extern void* memcpy(void* to, const void* from, size_t size);
extern int memcmp(const void* a, const void* b, size_t size);

typedef const void* CFTypeRef;
typedef const struct __CFString* CFStringRef;
typedef const struct __CFData* CFDataRef;
typedef const struct __CFDictionary* CFDictionaryRef;
typedef unsigned long CFTypeID;
typedef long CFIndex;
typedef int OSStatus;
typedef unsigned char Boolean;

extern const void* kCFTypeDictionaryKeyCallBacks;
extern const void* kCFTypeDictionaryValueCallBacks;
extern const CFTypeRef kCFBooleanTrue;
extern const CFTypeRef kSecClass;
extern const CFTypeRef kSecClassGenericPassword;
extern const CFTypeRef kSecAttrAccount;
extern const CFTypeRef kSecAttrAccessible;
extern const CFTypeRef kSecAttrAccessibleAfterFirstUnlock;
extern const CFTypeRef kSecReturnData;
extern const CFTypeRef kSecValueData;

extern CFDictionaryRef CFDictionaryCreate(CFTypeRef allocator, const void** keys, const void** values, CFIndex count,
                                          const void* key_callbacks, const void* value_callbacks);
extern CFStringRef CFStringCreateWithCString(CFTypeRef allocator, const char* text, unsigned encoding);
extern CFDataRef CFDataCreate(CFTypeRef allocator, const unsigned char* bytes, CFIndex length);
extern const unsigned char* CFDataGetBytePtr(CFDataRef data);
extern CFIndex CFDataGetLength(CFDataRef data);
extern void CFRelease(CFTypeRef object);
extern CFTypeID CFGetTypeID(CFTypeRef object);
extern CFTypeID CFStringGetTypeID(void);
extern CFTypeID CFDictionaryGetTypeID(void);
extern CFTypeID CTFontGetTypeID(void);
extern CFTypeID CTRunGetTypeID(void);

extern OSStatus SecItemAdd(CFDictionaryRef attributes, CFTypeRef* result);
extern OSStatus SecItemCopyMatching(CFDictionaryRef query, CFTypeRef* result);
extern OSStatus SecItemDelete(CFDictionaryRef query);

enum { kUtf8 = 0x08000100 };

OSStatus probe_add(const char* account, const char* secret, int with_accessible) {
    CFStringRef name = CFStringCreateWithCString(0, account, kUtf8);
    CFDataRef data = CFDataCreate(0, (const unsigned char*)secret, (CFIndex)strlen(secret));
    const void* keys[4] = {kSecClass, kSecAttrAccount, kSecValueData, kSecAttrAccessible};
    const void* values[4] = {kSecClassGenericPassword, name, data, kSecAttrAccessibleAfterFirstUnlock};
    CFDictionaryRef attributes = CFDictionaryCreate(0, keys, values, with_accessible ? 4 : 3,
                                                    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemAdd(attributes, 0);
    CFRelease(attributes);
    CFRelease(data);
    CFRelease(name);
    return status;
}

// Copies the secret into out; returns the status, or -1 when the result is not data.
OSStatus probe_read(const char* account, char* out, int capacity, int want_data) {
    CFStringRef name = CFStringCreateWithCString(0, account, kUtf8);
    const void* keys[3] = {kSecClass, kSecAttrAccount, kSecReturnData};
    const void* values[3] = {kSecClassGenericPassword, name, kCFBooleanTrue};
    CFDictionaryRef query = CFDictionaryCreate(0, keys, values, want_data ? 3 : 2, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    CFTypeRef result = 0;
    OSStatus status = SecItemCopyMatching(query, &result);
    if (status == 0 && want_data) {
        if (result == 0) {
            status = -1;
        } else {
            const CFIndex length = CFDataGetLength((CFDataRef)result);
            if (length >= capacity) {
                status = -1;
            } else {
                memcpy(out, CFDataGetBytePtr((CFDataRef)result), (size_t)length);
                out[length] = 0;
            }
            CFRelease(result);
        }
    } else if (status == 0 && result != 0) {
        status = -1;
    }
    CFRelease(query);
    CFRelease(name);
    return status;
}

OSStatus probe_delete(const char* account) {
    CFStringRef name = CFStringCreateWithCString(0, account, kUtf8);
    const void* keys[2] = {kSecClass, kSecAttrAccount};
    const void* values[2] = {kSecClassGenericPassword, name};
    CFDictionaryRef query =
        CFDictionaryCreate(0, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    CFRelease(name);
    return status;
}

// A class other than a generic password is not supported.
OSStatus probe_other_class(void) {
    CFStringRef name = CFStringCreateWithCString(0, "a", kUtf8);
    CFStringRef other = CFStringCreateWithCString(0, "inet", kUtf8);
    const void* keys[2] = {kSecClass, kSecAttrAccount};
    const void* values[2] = {other, name};
    CFDictionaryRef query =
        CFDictionaryCreate(0, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    CFRelease(other);
    CFRelease(name);
    return status;
}

OSStatus probe_missing_account(void) {
    const void* keys[1] = {kSecClass};
    const void* values[1] = {kSecClassGenericPassword};
    CFDictionaryRef query =
        CFDictionaryCreate(0, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = SecItemDelete(query);
    CFRelease(query);
    return status;
}

// 1 when the two CoreText IDs differ from each other and from every type created here.
int probe_coretext_ids(void) {
    CFStringRef text = CFStringCreateWithCString(0, "x", kUtf8);
    const CFTypeID string_id = CFGetTypeID(text);
    CFRelease(text);
    const CFTypeID font = CTFontGetTypeID(), run = CTRunGetTypeID();
    return font != run && font != string_id && run != string_id && font != CFDictionaryGetTypeID() &&
           run != CFDictionaryGetTypeID() && font == CTFontGetTypeID();
}

typedef const struct __CFArray* CFArrayRef;
typedef struct SSLContext* SSLContextRef;
typedef const void* SecTrustRef;
typedef OSStatus (*SSLReadFunc)(const void* connection, void* data, size_t* length);
typedef OSStatus (*SSLWriteFunc)(const void* connection, const void* data, size_t* length);

extern const void* kCFTypeArrayCallBacks;
extern const CFTypeRef kSecImportExportPassphrase;
extern const CFTypeRef kSecImportItemIdentity;
extern const CFTypeRef kSecImportItemCertChain;
extern CFArrayRef CFArrayCreate(CFTypeRef allocator, const void** values, CFIndex count, const void* callbacks);
extern CFIndex CFArrayGetCount(CFArrayRef array);
extern const void* CFArrayGetValueAtIndex(CFArrayRef array, CFIndex index);
extern const void* CFDictionaryGetValue(CFDictionaryRef dictionary, const void* key);
extern CFTypeRef CFURLCreateWithFileSystemPath(CFTypeRef allocator, CFStringRef path, long style, Boolean directory);
extern Boolean CFStringGetCString(CFStringRef string, char* buffer, CFIndex size, unsigned encoding);

extern int SecRandomCopyBytes(const void* rnd, size_t count, void* bytes);
extern OSStatus SecPKCS12Import(CFDataRef blob, CFDictionaryRef options, CFArrayRef* items);
extern OSStatus SecTrustSetAnchorCertificates(SecTrustRef trust, CFArrayRef anchors);
extern OSStatus SecTrustEvaluate(SecTrustRef trust, int* result);
extern CFIndex SecTrustGetCertificateCount(SecTrustRef trust);
extern OSStatus SecStaticCodeCreateWithPath(CFTypeRef url, unsigned flags, CFTypeRef* code);
extern OSStatus SecRequirementCreateWithString(CFStringRef text, unsigned flags, CFTypeRef* requirement);
extern OSStatus SecStaticCodeCheckValidityWithErrors(CFTypeRef code, unsigned flags, CFTypeRef requirement,
                                                     CFTypeRef* errors);
extern SSLContextRef SSLCreateContext(CFTypeRef allocator, int side, int type);
extern OSStatus SSLSetIOFuncs(SSLContextRef context, SSLReadFunc read, SSLWriteFunc write);
extern OSStatus SSLSetConnection(SSLContextRef context, const void* connection);
extern OSStatus SSLSetCertificate(SSLContextRef context, CFArrayRef certificates);
extern OSStatus SSLSetSessionOption(SSLContextRef context, int option, Boolean value);
extern OSStatus SSLSetPeerDomainName(SSLContextRef context, const char* name, size_t length);
extern OSStatus SSLSetALPNProtocols(SSLContextRef context, CFArrayRef protocols);
extern OSStatus SSLCopyALPNProtocols(SSLContextRef context, CFArrayRef* protocols);
extern OSStatus SSLHandshake(SSLContextRef context);
extern OSStatus SSLWrite(SSLContextRef context, const void* data, size_t length, size_t* written);
extern OSStatus SSLRead(SSLContextRef context, void* data, size_t length, size_t* read);
extern OSStatus SSLClose(SSLContextRef context);
extern OSStatus SSLGetSessionState(SSLContextRef context, int* state);
extern OSStatus SSLCopyPeerTrust(SSLContextRef context, SecTrustRef* trust);

enum { kWouldBlock = -9803, kPeerAuthCompleted = -9841, kServerSide = 0, kClientSide = 1, kBreakOnServerAuth = 0 };

// 1 when the default generator fills the buffer and any other generator is refused.
int probe_random(void) {
    unsigned char bytes[64] = {0};
    if (SecRandomCopyBytes(0, sizeof bytes, bytes) != 0) return 0;
    int nonzero = 0;
    for (size_t i = 0; i < sizeof bytes; ++i) nonzero |= bytes[i];
    return nonzero != 0 && SecRandomCopyBytes(bytes, 1, bytes) == -50;
}

// The requirement Qt checks for the App Sandbox fails; plain gets a requirement without an entitlement.
int probe_sandbox_check(int* plain) {
    CFTypeRef code = 0, sandbox = 0, other = 0;
    CFStringRef sandbox_text =
        CFStringCreateWithCString(0, "entitlement[\"com.apple.security.app-sandbox\"] exists", kUtf8);
    CFStringRef other_text = CFStringCreateWithCString(0, "anchor apple generic", kUtf8);
    CFStringRef path = CFStringCreateWithCString(0, "/Applications/RobloxStudio.app", kUtf8);
    CFTypeRef url = CFURLCreateWithFileSystemPath(0, path, 0, 1);
    SecStaticCodeCreateWithPath(url, 0, &code);
    SecRequirementCreateWithString(sandbox_text, 0, &sandbox);
    SecRequirementCreateWithString(other_text, 0, &other);
    const OSStatus status = SecStaticCodeCheckValidityWithErrors(code, 0, sandbox, 0);
    *plain = SecStaticCodeCheckValidityWithErrors(code, 0, other, 0);
    CFRelease(other);
    CFRelease(sandbox);
    CFRelease(code);
    CFRelease(url);
    CFRelease(path);
    CFRelease(other_text);
    CFRelease(sandbox_text);
    return status;
}

static CFArrayRef import_p12(const unsigned char* blob, long length, const char* passphrase, OSStatus* status) {
    CFDataRef data = CFDataCreate(0, blob, length);
    CFStringRef pass = CFStringCreateWithCString(0, passphrase, kUtf8);
    const void* keys[1] = {kSecImportExportPassphrase};
    const void* values[1] = {pass};
    CFDictionaryRef options =
        CFDictionaryCreate(0, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef items = 0;
    *status = SecPKCS12Import(data, options, &items);
    CFRelease(options);
    CFRelease(pass);
    CFRelease(data);
    return items;
}

// Status of an import with the given passphrase; chain gets the certificate count.
OSStatus probe_pkcs12(const unsigned char* blob, long length, const char* passphrase, long* chain) {
    OSStatus status = 0;
    CFArrayRef items = import_p12(blob, length, passphrase, &status);
    *chain = -1;
    if (status == 0) {
        CFDictionaryRef entry = (CFDictionaryRef)CFArrayGetValueAtIndex(items, 0);
        *chain = CFDictionaryGetValue(entry, kSecImportItemIdentity) != 0
                     ? CFArrayGetCount((CFArrayRef)CFDictionaryGetValue(entry, kSecImportItemCertChain))
                     : -2;
        CFRelease(items);
    }
    return status;
}

typedef struct {
    unsigned char data[65536];
    size_t length;
} Pipe;

typedef struct {
    Pipe* in;
    Pipe* out;
} Ends;

static OSStatus pipe_read(const void* connection, void* data, size_t* length) {
    Pipe* in = ((const Ends*)connection)->in;
    const size_t wanted = *length, got = wanted < in->length ? wanted : in->length;
    memcpy(data, in->data, got);
    for (size_t i = got; i < in->length; ++i) in->data[i - got] = in->data[i];
    in->length -= got;
    *length = got;
    return got < wanted ? kWouldBlock : 0;
}

static OSStatus pipe_write(const void* connection, const void* data, size_t* length) {
    Pipe* out = ((const Ends*)connection)->out;
    if (out->length + *length > sizeof out->data) return -36;
    memcpy(out->data + out->length, data, *length);
    out->length += *length;
    return 0;
}

static CFArrayRef string_array(const char* const* names, int count) {
    const void* values[4];
    for (int i = 0; i < count; ++i) values[i] = CFStringCreateWithCString(0, names[i], kUtf8);
    CFArrayRef array = CFArrayCreate(0, values, count, &kCFTypeArrayCallBacks);
    for (int i = 0; i < count; ++i) CFRelease(values[i]);
    return array;
}

static Pipe g_to_server, g_to_client;

typedef struct {
    int step;  // the first step that failed, 0 when all passed
    OSStatus status;
    int anchored;     // trust result with the server certificate as the only anchor
    int unanchored;   // trust result with no anchors
    long peer_chain;  // certificates in the client's peer trust
    char alpn[16];    // protocol the client negotiated
    char echoed[8];   // what came back from the server
    int restored;     // set to -1 to ask for the trust result after a reset to the system's anchors
} TlsReport;

#define CHECK(n, expr)              \
    do {                            \
        const OSStatus s_ = (expr); \
        if (s_ != 0) {              \
            report->step = (n);     \
            report->status = s_;    \
            return;                 \
        }                           \
    } while (0)

static void evaluate_peer(SSLContextRef client, CFTypeRef server_cert, TlsReport* report) {
    SecTrustRef trust = 0;
    CHECK(20, SSLCopyPeerTrust(client, &trust));
    report->peer_chain = SecTrustGetCertificateCount(trust);
    CFArrayRef none = CFArrayCreate(0, 0, 0, &kCFTypeArrayCallBacks);
    SecTrustSetAnchorCertificates(trust, none);
    SecTrustEvaluate(trust, &report->unanchored);
    CFRelease(none);
    const void* anchor[1] = {server_cert};
    CFArrayRef anchors = CFArrayCreate(0, anchor, 1, &kCFTypeArrayCallBacks);
    SecTrustSetAnchorCertificates(trust, anchors);
    SecTrustEvaluate(trust, &report->anchored);
    CFRelease(anchors);
    if (report->restored == -1) {
        SecTrustSetAnchorCertificates(trust, 0);
        SecTrustEvaluate(trust, &report->restored);
    }
    CFRelease(trust);
}

// A client and a server talk over in-memory pipes, the way QSslSocket drives SecureTransport.
void probe_tls(const unsigned char* blob, long length, TlsReport* report) {
    OSStatus status = 0;
    CFArrayRef items = import_p12(blob, length, "pw", &status);
    CHECK(1, status);
    CFDictionaryRef entry = (CFDictionaryRef)CFArrayGetValueAtIndex(items, 0);
    CFTypeRef identity = CFDictionaryGetValue(entry, kSecImportItemIdentity);
    CFTypeRef server_cert = CFArrayGetValueAtIndex((CFArrayRef)CFDictionaryGetValue(entry, kSecImportItemCertChain), 0);

    static Ends client_ends = {&g_to_client, &g_to_server}, server_ends = {&g_to_server, &g_to_client};
    g_to_server.length = g_to_client.length = 0;
    SSLContextRef client = SSLCreateContext(0, kClientSide, 0), server = SSLCreateContext(0, kServerSide, 0);
    CHECK(2, SSLSetIOFuncs(client, pipe_read, pipe_write));
    CHECK(3, SSLSetIOFuncs(server, pipe_read, pipe_write));
    CHECK(4, SSLSetConnection(client, &client_ends));
    CHECK(5, SSLSetConnection(server, &server_ends));
    const void* chain[1] = {identity};
    CFArrayRef certificates = CFArrayCreate(0, chain, 1, &kCFTypeArrayCallBacks);
    CHECK(6, SSLSetCertificate(server, certificates));
    CFRelease(certificates);
    CHECK(7, SSLSetSessionOption(client, kBreakOnServerAuth, 1));
    CHECK(8, SSLSetPeerDomainName(client, "localhost", 9));
    const char* offered[2] = {"h2", "http/1.1"};
    const char* accepted[1] = {"http/1.1"};
    CFArrayRef client_alpn = string_array(offered, 2), server_alpn = string_array(accepted, 1);
    CHECK(9, SSLSetALPNProtocols(client, client_alpn));
    CHECK(10, SSLSetALPNProtocols(server, server_alpn));
    CFRelease(client_alpn);
    CFRelease(server_alpn);

    OSStatus c = kWouldBlock, s = kWouldBlock;
    for (int round = 0; round < 32 && (c != 0 || s != 0); ++round) {
        if (c != 0) c = SSLHandshake(client);
        if (c == kPeerAuthCompleted) {
            evaluate_peer(client, server_cert, report);
            if (report->step != 0) return;
            c = SSLHandshake(client);
        }
        if (s != 0) s = SSLHandshake(server);
        if (c != 0 && c != kWouldBlock) CHECK(11, c);
        if (s != 0 && s != kWouldBlock) CHECK(12, s);
    }
    CHECK(13, c);
    CHECK(14, s);
    int state = 0;
    SSLGetSessionState(client, &state);
    if (state != 2) CHECK(15, state + 1000);

    CFArrayRef negotiated = 0;
    CHECK(16, SSLCopyALPNProtocols(client, &negotiated));
    if (CFArrayGetCount(negotiated) == 1)
        CFStringGetCString((CFStringRef)CFArrayGetValueAtIndex(negotiated, 0), report->alpn, sizeof report->alpn,
                           kUtf8);
    CFRelease(negotiated);

    size_t done = 0;
    char buffer[8] = {0};
    CHECK(17, SSLWrite(client, "ping", 4, &done));
    OSStatus r = SSLRead(server, buffer, 4, &done);
    if (r != 0 || done != 4 || memcmp(buffer, "ping", 4) != 0) CHECK(18, r != 0 ? r : 1);
    CHECK(19, SSLWrite(server, "pong", 4, &done));
    r = SSLRead(client, report->echoed, 4, &done);
    if (r != 0 && r != kWouldBlock) CHECK(21, r);
    SSLClose(client);
    SSLClose(server);
    CFRelease(client);
    CFRelease(server);
    CFRelease(items);
}

// What the client's handshake ends with when it checks the server itself, expecting peer.
OSStatus probe_tls_builtin(const unsigned char* blob, long length, const char* peer) {
    OSStatus status = 0;
    CFArrayRef items = import_p12(blob, length, "pw", &status);
    if (status != 0) return status;
    CFDictionaryRef entry = (CFDictionaryRef)CFArrayGetValueAtIndex(items, 0);
    const void* chain[1] = {CFDictionaryGetValue(entry, kSecImportItemIdentity)};
    CFArrayRef certificates = CFArrayCreate(0, chain, 1, &kCFTypeArrayCallBacks);

    static Ends client_ends = {&g_to_client, &g_to_server}, server_ends = {&g_to_server, &g_to_client};
    g_to_server.length = g_to_client.length = 0;
    SSLContextRef client = SSLCreateContext(0, kClientSide, 0), server = SSLCreateContext(0, kServerSide, 0);
    SSLSetIOFuncs(client, pipe_read, pipe_write);
    SSLSetIOFuncs(server, pipe_read, pipe_write);
    SSLSetConnection(client, &client_ends);
    SSLSetConnection(server, &server_ends);
    SSLSetCertificate(server, certificates);
    size_t name_length = 0;
    while (peer[name_length] != 0) ++name_length;
    SSLSetPeerDomainName(client, peer, name_length);

    status = kWouldBlock;
    for (int round = 0; round < 32 && status == kWouldBlock; ++round) {
        status = SSLHandshake(client);
        SSLHandshake(server);
    }
    CFRelease(client);
    CFRelease(server);
    CFRelease(certificates);
    CFRelease(items);
    return status;
}

int main(void) { return 0; }

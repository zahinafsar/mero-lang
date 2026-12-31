#include "../net.hpp"
#include "../system.hpp"

#include <cerrno>
#include <climits>
#include <cstring>
#include <string>

#ifdef _WIN32
#include "../windows.hpp"
#include <io.h>
#else
#include <arpa/inet.h>
#include <unistd.h>
#endif

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

using namespace trust;

namespace {

#ifndef _WIN32

const char *const systemAuthorities[] = {
    "/etc/ssl/cert.pem",
    "/etc/ssl/certs/ca-certificates.crt",
    "/etc/pki/tls/certs/ca-bundle.crt",
    "/etc/ssl/ca-bundle.pem",
    "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
};

std::string findAuthorities() {
  for (const char *path : systemAuthorities) {
    if (access(path, R_OK) == 0) {
      return path;
    }
  }
  return systemAuthorities[0];
}

#endif

SSL *sessionOf(Stream &stream) {
  return static_cast<SSL *>(stream.session);
}

SSL_CTX *contextOf(uint64_t handle) {
  return reinterpret_cast<SSL_CTX *>(static_cast<uintptr_t>(handle));
}

void failTls(const std::string &subject) {
  unsigned long code = ERR_peek_last_error();
  const char *reason = ERR_reason_error_string(code);
  std::string text = subject;
  if (reason != nullptr) {
    if (!text.empty()) {
      text += ": ";
    }
    text += reason;
  }
  if (text.empty()) {
    text = "the secure connection broke";
  }
  ERR_clear_error();
  setFailure(EPROTO, text);
}

int64_t failSession(Stream &stream, int result, int code) {
  if (code == SSL_ERROR_SYSCALL && ERR_peek_error() == 0) {
    if (result < 0 && errno != 0) {
      setFailure(errno);
    } else {
      setFailure(ECONNRESET);
    }
    return StreamFailed;
  }
  long verified = SSL_get_verify_result(sessionOf(stream));
  if (verified != X509_V_OK && SSL_is_init_finished(sessionOf(stream)) == 0) {
    ERR_clear_error();
    setFailure(EPROTO, std::string("the certificate was refused: ") + X509_verify_cert_error_string(verified));
    return StreamFailed;
  }
  failTls("");
  return StreamFailed;
}

int limitSize(size_t size) {
  if (size > INT_MAX) {
    return INT_MAX;
  }
  return static_cast<int>(size);
}

int64_t readSession(Stream &stream, char *data, size_t size) {
  SSL *session = sessionOf(stream);
  ERR_clear_error();
  errno = 0;
  int count = SSL_read(session, data, limitSize(size));
  if (count > 0) {
    return count;
  }
  int code = SSL_get_error(session, count);
  if (code == SSL_ERROR_ZERO_RETURN) {
    return StreamEnd;
  }
  if (code == SSL_ERROR_WANT_READ || code == SSL_ERROR_WANT_WRITE) {
    stream.readNeedsWrite = code == SSL_ERROR_WANT_WRITE;
    return StreamWaits;
  }
  return failSession(stream, count, code);
}

int64_t writeSession(Stream &stream, const char *data, size_t size) {
  SSL *session = sessionOf(stream);
  ERR_clear_error();
  errno = 0;
  int count = SSL_write(session, data, limitSize(size));
  if (count > 0) {
    return count;
  }
  int code = SSL_get_error(session, count);
  if (code == SSL_ERROR_WANT_READ || code == SSL_ERROR_WANT_WRITE) {
    stream.writeNeedsRead = code == SSL_ERROR_WANT_READ;
    return StreamWaits;
  }
  return failSession(stream, count, code);
}

void closeSession(Stream &stream) {
  SSL *session = sessionOf(stream);
  if (SSL_is_init_finished(session) != 0) {
    ERR_clear_error();
    SSL_shutdown(session);
  }
  ERR_clear_error();
  SSL_free(session);
  stream.session = nullptr;
}

int descriptorOf(BIO *link) {
  return static_cast<int>(reinterpret_cast<intptr_t>(BIO_get_data(link)));
}

int receiveCipher(BIO *link, char *data, int size) {
  BIO_clear_retry_flags(link);
  int64_t count = receiveBytes(descriptorOf(link), data, static_cast<size_t>(size));
  if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
    BIO_set_retry_read(link);
  } else if (count == 0) {
    BIO_set_flags(link, BIO_FLAGS_IN_EOF);
  }
  return static_cast<int>(count);
}

int sendCipher(BIO *link, const char *data, int size) {
  BIO_clear_retry_flags(link);
  int64_t count = sendBytes(descriptorOf(link), data, static_cast<size_t>(size));
  if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
    BIO_set_retry_write(link);
  }
  return static_cast<int>(count);
}

long controlCipher(BIO *link, int command, long, void *) {
  if (command == BIO_CTRL_FLUSH) {
    return 1;
  }
  if (command == BIO_CTRL_EOF && BIO_test_flags(link, BIO_FLAGS_IN_EOF) != 0) {
    return 1;
  }
  return 0;
}

void attachSocket(SSL *session, int descriptor) {
  static BIO_METHOD *const method = [] {
    BIO_METHOD *result = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "trust");
    BIO_meth_set_read(result, receiveCipher);
    BIO_meth_set_write(result, sendCipher);
    BIO_meth_set_ctrl(result, controlCipher);
    return result;
  }();
  BIO *link = BIO_new(method);
  if (link == nullptr) {
    fail("out of memory", librarySite());
  }
  BIO_set_data(link, reinterpret_cast<void *>(static_cast<intptr_t>(descriptor)));
  BIO_set_init(link, 1);
  SSL_set_bio(session, link, link);
}

const Cipher tlsCipher = {readSession, writeSession, closeSession};

void acceptSession(uint64_t handle, uint64_t context) {
  Stream &stream = streamOf(handle);
  SSL *session = SSL_new(contextOf(context));
  if (session == nullptr) {
    fail("out of memory", librarySite());
  }
  attachSocket(session, stream.watch->descriptor);
  SSL_set_accept_state(session);
  stream.session = session;
  stream.cipher = &tlsCipher;
}

void releaseContext(uint64_t handle) {
  SSL_CTX_free(contextOf(handle));
}

const Security tlsSecurity = {acceptSession, releaseContext};

SSL_CTX *createContext(const SSL_METHOD *method) {
  security = &tlsSecurity;
  SSL_CTX *context = SSL_CTX_new(method);
  if (context == nullptr) {
    failTls("cannot start TLS");
    return nullptr;
  }
  SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION);
  SSL_CTX_set_mode(context, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER | SSL_MODE_ENABLE_PARTIAL_WRITE |
                                SSL_MODE_RELEASE_BUFFERS);
  return context;
}

int chooseProtocol(SSL *, const unsigned char **chosen, unsigned char *length, const unsigned char *offered,
                   unsigned int offeredLength, void *) {
  static const unsigned char known[] = "\x08http/1.1";
  unsigned char *found = nullptr;
  if (SSL_select_next_proto(&found, length, known, sizeof(known) - 1, offered, offeredLength) != OPENSSL_NPN_NEGOTIATED) {
    return SSL_TLSEXT_ERR_NOACK;
  }
  *chosen = found;
  return SSL_TLSEXT_ERR_OK;
}

bool isAddress(const std::string &host) {
  unsigned char storage[16];
  return inet_pton(AF_INET, host.c_str(), storage) == 1 || inet_pton(AF_INET6, host.c_str(), storage) == 1;
}

}

extern "C" {

uint64_t trust_create_tls_client(const char *authorities, int64_t length) {
  clearFailure();
  SSL_CTX *context = createContext(TLS_client_method());
  if (context == nullptr) {
    return 0;
  }
  std::string path(authorities, static_cast<size_t>(length));
#ifdef _WIN32
  if (path.empty()) {
    if (SSL_CTX_load_verify_store(context, "org.openssl.winstore://") != 1) {
      failTls("cannot read the certificates of Windows");
      SSL_CTX_free(context);
      return 0;
    }
    SSL_CTX_set_verify(context, SSL_VERIFY_PEER, nullptr);
    return reinterpret_cast<uintptr_t>(context);
  }
#else
  if (path.empty()) {
    path = findAuthorities();
  }
#endif
  if (SSL_CTX_load_verify_file(context, path.c_str()) != 1) {
    failTls("cannot read the certificates in '" + path + "'");
    SSL_CTX_free(context);
    return 0;
  }
  SSL_CTX_set_verify(context, SSL_VERIFY_PEER, nullptr);
  return reinterpret_cast<uintptr_t>(context);
}

uint64_t trust_shared_tls_client() {
  clearFailure();
  static const uint64_t shared = trust_create_tls_client("", 0);
  if (shared == 0 && !hasFailure()) {
    setFailure(EPROTO, "cannot read the system certificates");
  }
  return shared;
}

uint64_t trust_create_tls_server(const char *certificate, int64_t certificateLength, const char *key,
                                 int64_t keyLength) {
  clearFailure();
  SSL_CTX *context = createContext(TLS_server_method());
  if (context == nullptr) {
    return 0;
  }
  std::string certificatePath(certificate, static_cast<size_t>(certificateLength));
  std::string keyPath(key, static_cast<size_t>(keyLength));
  if (SSL_CTX_use_certificate_chain_file(context, certificatePath.c_str()) != 1) {
    failTls("cannot use the certificate '" + certificatePath + "'");
  } else if (SSL_CTX_use_PrivateKey_file(context, keyPath.c_str(), SSL_FILETYPE_PEM) != 1) {
    failTls("cannot use the key '" + keyPath + "'");
  } else if (SSL_CTX_check_private_key(context) != 1) {
    failTls("the key '" + keyPath + "' does not belong to the certificate");
  } else {
    SSL_CTX_set_alpn_select_cb(context, chooseProtocol, nullptr);
    return reinterpret_cast<uintptr_t>(context);
  }
  SSL_CTX_free(context);
  return 0;
}

void trust_connect_tls(uint64_t handle, uint64_t context, const char *host, int64_t length) {
  Stream &stream = streamOf(handle);
  SSL *session = SSL_new(contextOf(context));
  if (session == nullptr) {
    fail("out of memory", librarySite());
  }
  std::string name(host, static_cast<size_t>(length));
  if (isAddress(name)) {
    X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(session), name.c_str());
  } else {
    SSL_set_tlsext_host_name(session, name.c_str());
    SSL_set_hostflags(session, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
    SSL_set1_host(session, name.c_str());
  }
  attachSocket(session, stream.watch->descriptor);
  SSL_set_connect_state(session);
  stream.session = session;
  stream.cipher = &tlsCipher;
}

int32_t trust_continue_handshake(uint64_t handle) {
  clearFailure();
  Stream &stream = streamOf(handle);
  SSL *session = sessionOf(stream);
  ERR_clear_error();
  errno = 0;
  int result = SSL_do_handshake(session);
  if (result == 1) {
    stream.readNeedsWrite = false;
    stream.writeNeedsRead = false;
    return 1;
  }
  int code = SSL_get_error(session, result);
  if (code == SSL_ERROR_WANT_READ || code == SSL_ERROR_WANT_WRITE) {
    stream.readNeedsWrite = code == SSL_ERROR_WANT_WRITE;
    return 0;
  }
  failSession(stream, result, code);
  return 1;
}

}

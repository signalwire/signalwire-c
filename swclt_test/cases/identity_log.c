/*
 * Copyright (c) 2026 SignalWire, Inc
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "swclt_test.h"

#define COUNT_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* The parts of the test URIs that must not be logged. */
static const char *HIDDEN_PARTS[] = {
	"FAKE_USER", "FAKE_PASS", "FAKE_HOST", "localhost", "127.0.0.1", "FAKE_PATH", "FAKE_QUERY", "FAKE_PARAM"
};

#define URI_PATH "FAKE_PATH?token=FAKE_QUERY"
#define VALID_URI "blade://FAKE_USER@127.0.0.1:2100/" URI_PATH ";key=FAKE_PARAM"
#define INVALID_URI "blade://FAKE_USER@127.0.0.1:2100/" URI_PATH ";FAKE_PARAM"		/* a parameter without a value */

/*
 * Checks that the expected lines were logged in this order with these levels and no more often, and
 * that no line has a hidden part or, if given, the port as ":<port>". Reports every mismatch and returns 0 if
 * there was one.
 */
static int check_log(const char *name, const test_log_line_t *expected, int expected_count, const char *port)
{
	const test_log_line_t *lines;
	int count = test_log_capture_stop(&lines);
	int next = 0, seen = 0, ok = 1;
	int i, j;

	for (i = 0; i < expected_count; i++) {
		for (j = next; j < count; j++) {
			if (lines[j].level == expected[i].level && !strcmp(lines[j].text, expected[i].text)) {
				break;
			}
		}
		if (j < count) {
			next = j + 1;
		} else {
			ks_log(KS_LOG_ERROR, "%s: FAIL, no line at level %d in its place: %s", name, expected[i].level, expected[i].text);
			ok = 0;
		}
	}

	for (j = 0; j < count; j++) {
		for (i = 0; i < expected_count; i++) {
			if (!strcmp(lines[j].text, expected[i].text)) {
				seen++;
				break;
			}
		}
		for (i = 0; i < COUNT_OF(HIDDEN_PARTS); i++) {
			if (strstr(lines[j].text, HIDDEN_PARTS[i])) {
				ks_log(KS_LOG_ERROR, "%s: FAIL, %s in the line at level %d: %s", name, HIDDEN_PARTS[i], lines[j].level, lines[j].text);
				ok = 0;
			}
		}
		if (port && strstr(lines[j].text, port)) {
			ks_log(KS_LOG_ERROR, "%s: FAIL, %s in the line at level %d: %s", name, port, lines[j].level, lines[j].text);
			ok = 0;
		}
	}

	if (seen != expected_count) {
		ks_log(KS_LOG_ERROR, "%s: FAIL, %d lines with an expected text instead of %d", name, seen, expected_count);
		ok = 0;
	}

	if (ok) {
		ks_log(KS_LOG_INFO, "%s: PASS, %d lines checked", name, count);
	}

	return ok;
}

static int run_session_case(void)
{
	static const test_log_line_t expected[] = {
		{ KS_LOG_LEVEL_INFO, "Session created" },
		{ KS_LOG_LEVEL_DEBUG, "Parsing identity uri" },
		{ KS_LOG_LEVEL_DEBUG, "Parsing identity uri" },
		{ KS_LOG_LEVEL_INFO, "Updated session target" },
		{ KS_LOG_LEVEL_DEBUG, "Parsing identity uri" },
		{ KS_LOG_LEVEL_ERROR, "Invalid identity uri" }
	};
	swclt_sess_t *sess = NULL;

	test_log_capture_start();

	REQUIRE(!swclt_sess_create(&sess, VALID_URI, g_uncertified_config));
	REQUIRE(!swclt_sess_target_set(sess, VALID_URI));
	REQUIRE(swclt_sess_target_set(sess, INVALID_URI));
	REQUIRE(!swclt_sess_destroy(&sess));

	return check_log("session create and target change", expected, COUNT_OF(expected), NULL);
}

static int run_invalid_session_case(void)
{
	static const test_log_line_t expected[] = {
		{ KS_LOG_LEVEL_INFO, "Session created" },
		{ KS_LOG_LEVEL_DEBUG, "Parsing identity uri" },
		{ KS_LOG_LEVEL_ERROR, "Invalid identity uri" }
	};
	swclt_sess_t *sess = NULL;

	test_log_capture_start();

	REQUIRE(swclt_sess_create(&sess, INVALID_URI, g_uncertified_config));
	REQUIRE(!sess);

	return check_log("session create with an invalid uri", expected, COUNT_OF(expected), NULL);
}

/* A host name label has at most 63 characters, so getaddrinfo() refuses this one without a lookup. */
#define NO_HOST "FAKE_HOST_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"

/* Connects to hosts that do not resolve, most of them are another part of the uri taken for the host. */
static int run_unresolved_cases(ks_pool_t *pool)
{
	test_log_line_t expected[] = {
		{ KS_LOG_LEVEL_DEBUG, "Parsing identity uri" },
		{ KS_LOG_LEVEL_INFO, "Initiating connection" },
		{ KS_LOG_LEVEL_INFO, "Connecting" },
		{ KS_LOG_LEVEL_INFO, "Web socket initiating connection" },
		{ KS_LOG_LEVEL_DEBUG, "Resolving address" },
		{ KS_LOG_LEVEL_WARNING }
	};
	static const struct {
		const char *name;
		const char *uri;
	} cases[] = {
		{ "a host", NO_HOST ":2100" },
		{ "a query after the host", NO_HOST "?token=FAKE_QUERY" },
		{ "a password", NO_HOST ":1234FAKE_PASS@127.0.0.1" },
		{ "a second '@'", "FAKE_USER@" NO_HOST "@127.0.0.1" }
	};
	int i, ok = 1;

	for (i = 0; i < COUNT_OF(cases); i++) {
		swclt_ident_t ident = { 0 };
		swclt_conn_t *conn = NULL;
		ks_sockaddr_t addr;
		ks_status_t status;

		test_log_capture_start();

		REQUIRE(!swclt_ident_from_str(&ident, pool, cases[i].uri));
		REQUIRE(!strncmp(ident.host, NO_HOST, strlen(NO_HOST)));

		REQUIRE(status = ks_addr_getbyname(ident.host, 0, AF_INET, &addr));
		ks_snprintf(expected[5].text, sizeof(expected[5].text), "Failed to resolve the address: %d", (int)status);

		REQUIRE(swclt_conn_connect(&conn, NULL, NULL, &ident, NULL, NULL, NULL, NULL, NULL));
		REQUIRE(!conn);

		swclt_ident_destroy(&ident);

		if (!check_log(cases[i].name, expected, COUNT_OF(expected), NULL)) {
			ok = 0;
		}
	}

	return ok;
}

/* Neither the name in the uri, nor the address it resolves to, nor the port is logged. */
static int run_connect_case(ks_pool_t *pool)
{
	test_log_line_t expected[] = {
		{ KS_LOG_LEVEL_INFO, "Initiating connection" },
		{ KS_LOG_LEVEL_INFO, "Connecting" },
		{ KS_LOG_LEVEL_INFO, "Web socket initiating connection" },
		{ KS_LOG_LEVEL_DEBUG, "Resolving address" },
		{ KS_LOG_LEVEL_INFO, "Performing connect try: 0" },
		{ KS_LOG_LEVEL_WARNING },
		{ KS_LOG_LEVEL_INFO, "Performing connect try: 1" },
		{ KS_LOG_LEVEL_WARNING }
	};
	swclt_ident_t ident = { 0 };
	swclt_conn_t *conn = NULL;
	ks_socket_t sock;
	ks_sockaddr_t addr;
	socklen_t addr_len = sizeof(addr.v.v4);
	char uri[256], port[16];

	ks_snprintf(expected[5].text, sizeof(expected[5].text), "Connect try 0 failed: %d", (int)KS_STATUS_FAIL);
	ks_snprintf(expected[7].text, sizeof(expected[7].text), "Connect try 1 failed: %d", (int)KS_STATUS_FAIL);

	/* The socket is bound and does not listen, so the port refuses connections while it is open. */
	REQUIRE(ks_addr_set(&addr, "127.0.0.1", 0, AF_INET) == KS_STATUS_SUCCESS);
	REQUIRE((sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) != KS_SOCK_INVALID);
	REQUIRE(ks_addr_bind(sock, &addr) == KS_STATUS_SUCCESS);
	REQUIRE(getsockname(sock, (struct sockaddr *)&addr.v.v4, &addr_len) == 0);
	ks_snprintf(port, sizeof(port), ":%d", (int)ks_addr_get_port(&addr));

	ks_snprintf(uri, sizeof(uri), "blade://FAKE_USER@localhost%s/" URI_PATH ";key=FAKE_PARAM", port);
	REQUIRE(!swclt_ident_from_str(&ident, pool, uri));
	REQUIRE(!strcmp(ident.host, "localhost") && !strcmp(ident.path, URI_PATH));

	test_log_capture_start();

	REQUIRE(swclt_conn_connect(&conn, NULL, NULL, &ident, NULL, NULL, NULL, NULL, NULL));
	REQUIRE(!conn);

	swclt_ident_destroy(&ident);
	ks_socket_close(&sock);

	return check_log("connect to a closed port", expected, COUNT_OF(expected), port);
}

void test_identity_log(ks_pool_t *pool)
{
	int session_ok = run_session_case();
	int invalid_session_ok = run_invalid_session_case();
	int unresolved_ok = run_unresolved_cases(pool);
	int connect_ok = run_connect_case(pool);

	REQUIRE(session_ok);
	REQUIRE(invalid_session_ok);
	REQUIRE(unresolved_ok);
	REQUIRE(connect_ok);
}

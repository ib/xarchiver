/*
 *  Copyright (C) 2006 Giuseppe Torelli - <colossus73@gmail.com>
 *  Copyright (C) 2016 Ingo Brückl
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 *  MA 02110-1301 USA.
 */

#include "config.h"

#ifdef HAVE_SOCKET

#include "socket.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <gtk/gtk.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include "window.h"

socket_info_t socket_info = { .fd = -1 };

/* (Unix domain) socket support; taken from Geany */

static int socket_connect_unix (const gchar *path)
{
	int sock;
	struct sockaddr_un addr;

	sock = socket(PF_UNIX, SOCK_STREAM, 0);

	if (sock < 0)
	{
		perror("fd_connect_unix(): socket");
		return -1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);

	if (connect(sock, (struct sockaddr *) &addr, sizeof(addr)) < 0)
	{
		close(sock);
		return -1;
	}

	return sock;
}

static int socket_open_unix (const gchar *path)
{
	int sock;
	struct sockaddr_un addr;
	int val;

	sock = socket(PF_UNIX, SOCK_STREAM, 0);

	if (sock < 0)
	{
		perror("sock_open_unix(): socket");
		return -1;
	}

	val = 1;

	if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val)) < 0)
	{
		perror("setsockopt");
		close(sock);
		return -1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);

	if (bind(sock, (struct sockaddr *) &addr, sizeof(addr)) < 0)
	{
		perror("bind");
		close(sock);
		return -1;
	}

	if (listen(sock, 1) < 0)
	{
		perror("listen");
		close(sock);
		return -1;
	}

	return sock;
}

static int socket_check_io (int fd, GIOCondition cond)
{
	struct timeval timeout;
	fd_set fds;
	int flags;

	timeout.tv_sec  = 60;
	timeout.tv_usec = 0;

	// checking for non-blocking mode
	flags = fcntl(fd, F_GETFL, 0);

	if (flags < 0)
	{
		perror("fcntl");
		return 0;
	}

	if ((flags & O_NONBLOCK) != 0)
		return 0;

	FD_ZERO(&fds);
	FD_SET(fd, &fds);

	if (cond == G_IO_IN)
		select(fd + 1, &fds, NULL, NULL, &timeout);
	else
		select(fd + 1, NULL, &fds, NULL, &timeout);

	if (FD_ISSET(fd, &fds))
		return 0;
	else
		return -1;
}

static ssize_t socket_write (int fd, const char *buf, size_t len)
{
	if (socket_check_io(fd, G_IO_OUT) < 0)
		return -1;

	return write(fd, buf, len);
}

static ssize_t socket_write_all (int fd, const char *buf, size_t len)
{
	ssize_t n, wrlen = 0;

	while (len)
	{
		n = socket_write(fd, buf, len);

		if (n <= 0)
			return -1;

		len -= n;
		wrlen += n;
		buf += n;
	}

	return wrlen;
}

static ssize_t socket_recv (int fd, char *buf, size_t len, int flags)
{
	if (socket_check_io(fd, G_IO_IN) < 0)
		return -1;

	return recv(fd, buf, len, flags);
}

static ssize_t socket_read (int fd, char *buf, size_t len)
{
	if (socket_check_io(fd, G_IO_IN) < 0)
		return -1;

	return read(fd, buf, len);
}

static ptrdiff_t socket_gets (int fd, char *buf, size_t len)
{
	char *bp = buf, *newline;
	ssize_t n;

	if (len-- <= 1)
		return -1;

	do
	{
		if ((n = socket_recv(fd, bp, len, MSG_PEEK)) <= 0)
			return -1;

		if ((newline = memchr(bp, '\n', n)))
			n = newline - bp + 1;

		if ((n = socket_read(fd, bp, n)) < 0)
			return -1;

		bp += n;
		len -= n;
	}
	while (!newline && len);

	*bp = 0;

	return bp - buf;
}

int socket_init (int argc, char **argv)
{
	GdkDisplay *display;
	int sock;

	display = gdk_display_get_default();

	if (!socket_info.fname)
		socket_info.fname = g_strconcat("/tmp/." PACKAGE "-socket", display ? gdk_display_get_name(display) : ":0", "-", g_get_user_name(), NULL);

	sock = socket_connect_unix(socket_info.fname);

	if (sock < 0)
	{
		unlink(socket_info.fname);
		socket_info.fd = socket_open_unix(socket_info.fname);

		return socket_info.fd;
	}

	// remote command mode; we have another running instance that we want to use
	if (argc > 1)
	{
		int i;
		char *filename;

		socket_write_all(sock, "open\n", 5);

		for (i = 1; i < argc && argv[i] != NULL; i++)
		{
			filename = argv[i];

			if (filename != NULL)
			{
				socket_write_all(sock, filename, strlen(filename));
				socket_write_all(sock, "\n", 1);
			}
		}

		socket_write_all(sock, ".\n", 2);
	}

	close(sock);

	return SOCKET_EXISTS;
}

int socket_finalize ()
{
	if (socket_info.fd < 0)
		return -1;

	if (socket_info.watch > 0)
		g_source_remove(socket_info.watch);

	if (socket_info.ioc)
	{
		g_io_channel_shutdown(socket_info.ioc, FALSE, NULL);
		g_io_channel_unref(socket_info.ioc);
		socket_info.ioc = NULL;
	}

	unlink(socket_info.fname);
	g_free(socket_info.fname);

	return 0;
}

gboolean socket_process_input (GIOChannel *source, GIOCondition condition, gpointer window)
{
	gint fd;
	int sock;
	char buf[4096];
	gchar *buf_to_free;
	struct sockaddr_in caddr;
	size_t caddr_len = sizeof(caddr);

	fd = g_io_channel_unix_get_fd(source);
	sock = accept(fd, (struct sockaddr *) &caddr, &caddr_len);

	// first, get the command
	if (socket_gets(sock, buf, sizeof(buf)) != -1 && strncmp(buf, "open", 4) == 0)
	{
		while (socket_gets(sock, buf, sizeof(buf)) != -1 && *buf != '.')
		{
			g_strstrip(buf); // remove "\n"
			buf_to_free = g_strdup(buf);

			if (g_file_test(buf, G_FILE_TEST_IS_REGULAR | G_FILE_TEST_IS_SYMLINK))
				xa_open_archive(NULL, buf_to_free);
		}

		gtk_window_deiconify(GTK_WINDOW(window));
	}

	close(sock);

	return TRUE;
}

#endif

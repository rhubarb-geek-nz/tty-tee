/**************************************************************************
 *
 *  Copyright 2026, Roger Brown
 *
 *  This file is part of rhubarb-geek-nz/tty-tee.
 *
 *  This program is free software: you can redistribute it and/or modify it
 *  under the terms of the GNU Lesser General Public License as published by the
 *  Free Software Foundation, either version 3 of the License, or (at your
 *  option) any later version.
 *
 *  This program is distributed in the hope that it will be useful, but WITHOUT
 *  ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 *  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 *  more details.
 *
 *  You should have received a copy of the GNU Lesser General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>
 *
 */

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/time.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
#include <signal.h>
#include <stdio.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <string.h>

#ifdef HAVE_TERMIOS_H
#	include <termios.h>
#endif

#ifdef HAVE_STRINGS_H
#	include <strings.h>
#endif

#ifdef DEBUG_TRACE
#	define TRACE(x)     { char *_x=x; fprintf(stderr,"%s\r\n",_x); fflush(stderr); }
#else
#	define TRACE(x)
#endif

static char *pty_name;
struct termios mode_original;

static int set_nonblocking(int fd)
{
#ifdef HAVE_FCNTL_F_SETFL_O_NDELAY
	int i=fcntl(fd,F_SETFL,O_NDELAY);
	if (i < 0)
	{
		perror("F_SETFL,O_NDELAY");
	}
#else
	int ul=1;
	int i=ioctl(fd,FIONBIO,(void *)&ul);
	if (i)
	{
		perror("FIONBIO");
	}
#endif
	return i;
}

static int pty_master(void)
{
	int master_fd=posix_openpt(O_RDWR);

	if (master_fd!=-1)
	{
		grantpt(master_fd);
		unlockpt(master_fd);
		pty_name=ptsname(master_fd);
	}
	else
	{
		perror("posix_openpt");
		exit(1);
	}

	TRACE("open master complete")

	return master_fd;
}

static void winch(int tty_fd,int master_fd)
{
	if (tty_fd != -1)
	{
		struct winsize ws;

		if (ioctl(tty_fd,TIOCGWINSZ,&ws) == -1)
		{
			perror("TIOCGWINSZ");
		}
		else
		{
			if (ioctl(master_fd,TIOCSWINSZ,&ws) == -1)
			{
				perror("TIOCSWINSZ");
			}
		}
	}
}

static int handler_fd=-1;

static void handler(int i)
{
	if (handler_fd != -1)
	{
		char buf[1];
		int rc;
		buf[0]=(char)i;
		rc=write(handler_fd,buf,sizeof(buf));
		if (rc)
		{
			/* -Werror=unused-but-set-variable */
		}
	}
}

struct buffer
{
     int len,off;
     int fd_read,fd_write;
     char buf[16];
};

static int room(struct buffer *buf)
{
	if (buf->fd_read < 0) return -1;

	return sizeof(buf->buf) - buf->off - buf->len;
}

static int do_read(struct buffer *buf)
{
	int r=room(buf);

	if (r > 0)
	{
		r=read(buf->fd_read,buf->buf+buf->off,r);

		if (r > 0)
		{
			buf->len+=r;
		}
		else
		{
			if (r < 0)
			{
				int e=errno;

				if (e!=EWOULDBLOCK)
				{
					buf->fd_read=-1;
				}
			}
			else
			{
				buf->fd_read=-1;
			}
		}
	}
	
	return r;
}

static int do_write(struct buffer *buf)
{
	int r=0;

	if (buf->len)
	{
		r=write(buf->fd_write,buf->buf+buf->off,buf->len);

		if (r > 0)
		{
			buf->off+=r;
			buf->len-=r;

			if (!buf->len) 
			{
				buf->off=0;
			}
		}
	
		if (r < 0)
		{
			perror("do_write");
		}
	}

	return r;
}

static void myexit(void)
{
	tcsetattr(0,TCSADRAIN,&mode_original);
}

static int must_write(int fd,const char *p, int len)
{
	int n=0;

	while (len)
	{
		int i = write(fd,p,len);

		if (i > 0)
		{
			p+=i;
			len-=i;
			n+=i;
		}
		else
		{
			int e=errno;

			if (e != EINTR)
			{
				if (e == EAGAIN)
				{
					fd_set fdw;
					FD_ZERO(&fdw);
					FD_SET(fd,&fdw);
					i=select(fd+1,NULL,&fdw,NULL,NULL);
					if (i < 0) break;
				}
				else
				{
					break;
				}
			}
		}
	}

	return n;
}

int main(int argc,char **argv)
{
	pid_t pid=-1;
	int master_fd=-1;
	int rc=1;
	sigset_t newSigSet,oldSigSet;
	int tty_size_fd=-1;

	sigemptyset(&newSigSet);
	sigaddset(&newSigSet,SIGCHLD);
	sigaddset(&newSigSet,SIGHUP);
	sigaddset(&newSigSet,SIGINT);
	sigaddset(&newSigSet,SIGQUIT);
	sigaddset(&newSigSet,SIGWINCH);

	if (sigprocmask(SIG_BLOCK,&newSigSet,&oldSigSet) == -1)
	{
		perror("sigprocmask SIG_BLOCK ,SIGCHLD");
		return 1;
	}

	if (isatty(1))
	{
		tty_size_fd=1;
	}
	else
	{
		if (isatty(2))
		{
			tty_size_fd=2;
		}
		else
		{
			if (isatty(0))
			{
				tty_size_fd=0;
			}
		}
	}

	master_fd=pty_master();

	if (master_fd < 0) 
	{
		fprintf(stderr,"failed to alloc pty\n");

		return 1;
	}

	pid=fork();

	if (pid)
	{
		int status=0;
		struct buffer inp;
		struct termios mode_raw;
		int pipes[2]={-1,-1};
		int signal_fd=-1;
		struct sigaction sa;
		pipes[0]=-1;
		pipes[1]=-1;

		TRACE("open master non-block")

		if (set_nonblocking(master_fd))
		{
			perror("set_nonblocking");
			return 1;
		}

		if (pipe(pipes))
		{
			perror("pipe");
			return 1;
		}

		signal_fd=pipes[0];
		handler_fd=pipes[1];

		memset(&sa,0,sizeof(sa));
		sa.sa_handler=handler;
		sa.sa_flags=SA_RESTART;

		sigaction(SIGQUIT,&sa,NULL);
		sigaction(SIGINT,&sa,NULL);
		sigaction(SIGPIPE,&sa,NULL);
		sigaction(SIGHUP,&sa,NULL);
		sigaction(SIGCHLD,&sa,NULL);
		sigaction(SIGWINCH,&sa,NULL);

		sigprocmask(SIG_SETMASK,&oldSigSet,NULL);

		if (isatty(0) && !tcgetattr(0,&mode_raw))
		{
			mode_original=mode_raw;
			cfmakeraw(&mode_raw);
			tcsetattr(0,TCSADRAIN,&mode_raw);
			atexit(myexit);
		}

		inp.len=0;
		inp.off=0;
		inp.fd_read=0;
		inp.fd_write=master_fd;

		while (master_fd != -1)
		{
			fd_set fdr,fdw,fde;
			int i=master_fd;

			FD_ZERO(&fdr);
			FD_ZERO(&fdw);
			FD_ZERO(&fde);

			if (inp.len && (inp.fd_write!=-1)) { FD_SET(inp.fd_write,&fdw); }

			if (room(&inp)>0) { FD_SET(inp.fd_read,&fdr); }
			
			FD_SET(signal_fd,&fdr);

			if (signal_fd>i) { i=signal_fd; }

			FD_SET(master_fd,&fdr);

			TRACE("select");

			i=select(i+1,&fdr,&fdw,&fde,NULL);

			if (i > 0)
			{
				if ((inp.fd_write!=-1) && FD_ISSET(inp.fd_write,&fdw))
				{
					if (do_write(&inp) < 0)
					{
						TRACE("break on do_write");
						break;
					}

					continue;
				}

				if ((inp.fd_read >=0) && FD_ISSET(inp.fd_read,&fdr))
				{
					do_read(&inp);

					continue;
				}

				if ((master_fd>=0) && FD_ISSET(master_fd,&fdr))
				{
					char buf[4096];

					i=read(master_fd,buf,sizeof(buf));

					if (i < 0)
					{
						TRACE("break on read master");
						close(master_fd);
						master_fd=-1;
						break;
					}

					if (i == 0)
					{
						TRACE("break on read master - EOF");
						close(master_fd);
						master_fd=-1;
						break;
					}

					if ((must_write(1,buf,i)==i) && (must_write(2,buf,i)==i))
					{
						continue;
					}

					perror("write output");

					break;
				}

				if (FD_ISSET(signal_fd,&fdr))
				{
					char sig[1];
					int rc;
					TRACE("signal handler");
					rc=read(signal_fd,sig,sizeof(sig));

					if (rc > 0)
					{
						int quit=0;

						switch (sig[0])
						{
							case SIGHUP:
								TRACE("SIGHUP received");
								break;
							case SIGINT:
								TRACE("SIGINT received");
								kill(pid,sig[0]);
								break;
							case SIGQUIT:
								TRACE("SIGQUIT received");
								kill(pid,sig[0]);
								break;
							case SIGCHLD:
								TRACE("SIGCHLD received");
								quit=1;
								break;
							case SIGWINCH:
								TRACE("SIGWINCH received");
								winch(tty_size_fd,master_fd);
								break;
							default:
								TRACE("unknown signal received");
								break;
						}

						if (quit)
						{
							break;
						}
					}
					else
					{
						if (rc==0) break;
						perror("read signal_fd");
						break;
					}

				}
			}
			else
			{
				if (errno != EINTR)
				{
					perror("select");

					break;
				}
			}
		}

		TRACE("out of loop");

		waitpid(pid,&status,0);

		pid=-1;

		TRACE("waitpid returned");

		if (WIFEXITED(status))
		{
			TRACE("WIFEXITED");

			rc=WEXITSTATUS(status);
		}

		while (master_fd!=-1)
		{
			int i;
			char buf[4096];
			TRACE("drain master read");
			i=read(master_fd,buf,sizeof(buf));

			if (i <= 0)
			{
				TRACE("drain master close");
				close(master_fd);
				master_fd=-1;
			}
			else
			{
				TRACE("drain master write");
				must_write(1,buf,i);
				must_write(2,buf,i);
			}
		}
	}
	else
	{
		sigprocmask(SIG_SETMASK,&oldSigSet,NULL);

		{
			/* child */
			int slave_fd=-1;

			TRACE("setsid")

			if (setsid() < 0)
			{
				perror("ptyexec: setsid");

				_exit(1);
			}

			slave_fd=open(pty_name,O_RDWR);

			if (slave_fd < 0) 
			{
				perror(pty_name);
				_exit(1);
			}

			TRACE("about to set window size");
			winch(tty_size_fd,master_fd);
			TRACE("about to duplicate the slave_fd to stdio");

			if (dup2(slave_fd,0)==-1) { perror("dup stdin") ; _exit(1); }
			if (dup2(slave_fd,1)==-1) { perror("dup stdout"); _exit(1); }
			if (dup2(slave_fd,2)==-1) { perror("dup stderr") ; _exit(1); }

			close(slave_fd); 
			close(master_fd);

			master_fd=-1;
			slave_fd=-1;

			if (argc==1)
			{
				char *argv2[2];
				char *p=getenv("SHELL");
				if (!p) p="/bin/sh";
				argv2[0]=p;
				argv2[1]=NULL;
				execvp(p,argv2);
				perror(p);
			}
			else
			{
				execvp(argv[1],argv+1);
				perror(argv[1]);
			}
		}

		_exit(1);
	}

	return rc;
}

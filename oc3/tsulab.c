#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/printk.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h> 
#include <linux/time.h> 
#include <linux/timekeeping.h>
#include <linux/version.h>

#define PROC_NAME     "tsulab"
#define SESSION_MONTH 1 
#define SESSION_DAY   9

static struct proc_dir_entry *proc_entry;

static time64_t seconds_until_session(void)
{
	time64_t now = ktime_get_real_seconds();
	time64_t target;
	struct tm tm;
	int year;

	time64_to_tm(now, 0, &tm);
	year = tm.tm_year + 1900;

	target = mktime64(year, SESSION_MONTH, SESSION_DAY, 0, 0, 0);
	if (target <= now)
		target = mktime64(year + 1, SESSION_MONTH, SESSION_DAY, 0, 0, 0);

	return target - now;
}

static ssize_t tsulab_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
	char kbuf[128];
	int len;
	size_t remaining;

	len = scnprintf(kbuf, sizeof(kbuf),
			"Seconds until the session start (Jan 9): %lld\n",
			(long long)seconds_until_session());

	if (*ppos >= len)
		return 0;

	remaining = len - *ppos;
	if (count > remaining)
		count = remaining;

	if (copy_to_user(buf, kbuf + *ppos, count))
		return -EFAULT;

	*ppos += count;
	return count;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops tsulab_proc_ops = {
	.proc_read = tsulab_read,
};
#else
static const struct file_operations tsulab_proc_ops = {
	.read = tsulab_read,
};
#endif

static int __init tsulab_init(void)
{
	pr_info("Welcome to the Tomsk State University\n");

	proc_entry = proc_create(PROC_NAME, 0444, NULL, &tsulab_proc_ops);
	if (!proc_entry) {
		pr_err("tsulab: cannot create /proc/%s\n", PROC_NAME);
		return -ENOMEM;
	}

	return 0;
}

static void __exit tsulab_exit(void)
{
	proc_remove(proc_entry);
	pr_info("Tomsk State University forever!\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("TSU IPMKN student");
MODULE_DESCRIPTION("OS lab: /proc/tsulab with seconds until the session (Jan 9)");
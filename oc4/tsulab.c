#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/printk.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/workqueue.h>
#include <linux/delay.h>
#include <linux/random.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/version.h>

#define TSULAB_WQ_NAME	"tsulab_queue"
#define PROC_NAME	"tsulab"
#define MIN_STAGES	2
#define MAX_STAGES	6

static unsigned int nworks = 5;
module_param(nworks, uint, 0444);
MODULE_PARM_DESC(nworks, "Number of works queued at load (1..64)");

static unsigned int max_active = 2;
module_param(max_active, uint, 0444);
MODULE_PARM_DESC(max_active, "Max concurrently running works (1..16)");

static unsigned int stage_ms = 1000;
module_param(stage_ms, uint, 0444);
MODULE_PARM_DESC(stage_ms, "Base stage duration in ms (forced to >= 1000)");

enum lab_state { LAB_QUEUED, LAB_RUNNING, LAB_DONE, LAB_CANCELLED };

struct lab_work {
	struct work_struct work;
	struct list_head list;
	unsigned int id;
	unsigned int stages;
	unsigned int stage_ms;
	unsigned int completed;
	enum lab_state state;
};

static struct workqueue_struct *lab_wq;
static LIST_HEAD(lab_works);
static DEFINE_MUTEX(lab_lock);
static atomic_t stopping = ATOMIC_INIT(0);
static struct proc_dir_entry *proc_entry;

static const char *state_name(enum lab_state s)
{
	switch (s) {
	case LAB_QUEUED:	return "queued";
	case LAB_RUNNING:	return "running";
	case LAB_DONE:		return "done";
	default:		return "cancelled";
	}
}

static void lab_work_handler(struct work_struct *work)
{
	struct lab_work *item = container_of(work, struct lab_work, work);
	unsigned int stage;

	mutex_lock(&lab_lock);
	item->state = LAB_RUNNING;
	mutex_unlock(&lab_lock);

	pr_info("tsulab: work %u started (%u stages x %u ms)\n",
		item->id, item->stages, item->stage_ms);

	for (stage = 1; stage <= item->stages; stage++) {
		if (atomic_read(&stopping)) {
			pr_info("tsulab: work %u: stop requested before stage %u/%u\n",
				item->id, stage, item->stages);
			break;
		}

		pr_info("tsulab: work %u: stage %u/%u\n",
			item->id, stage, item->stages);

		msleep(item->stage_ms);	/* сон, а не активное ожидание */

		mutex_lock(&lab_lock);
		item->completed = stage;
		mutex_unlock(&lab_lock);
	}

	mutex_lock(&lab_lock);
	item->state = (item->completed == item->stages) ? LAB_DONE : LAB_CANCELLED;
	pr_info("tsulab: work %u handler finished: %u/%u stages (%s)\n",
		item->id, item->completed, item->stages, state_name(item->state));
	mutex_unlock(&lab_lock);
}

static int tsulab_show(struct seq_file *m, void *v)
{
	struct lab_work *item;
	unsigned int total = 0, running = 0, queued = 0, done = 0, cancelled = 0;

	mutex_lock(&lab_lock);

	seq_printf(m, "queue '%s': max_active=%u, stopping=%d\n",
		   TSULAB_WQ_NAME, max_active, atomic_read(&stopping));

	list_for_each_entry(item, &lab_works, list) {
		total++;
		switch (item->state) {
		case LAB_RUNNING:	running++;	break;
		case LAB_QUEUED:	queued++;	break;
		case LAB_DONE:		done++;		break;
		default:		cancelled++;	break;
		}
		seq_printf(m, "work %2u: %-9s stages %u/%u, stage %u ms\n",
			   item->id, state_name(item->state),
			   item->completed, item->stages, item->stage_ms);
	}

	seq_printf(m, "total=%u running=%u queued=%u done=%u cancelled=%u\n",
		   total, running, queued, done, cancelled);

	mutex_unlock(&lab_lock);
	return 0;
}

static int tsulab_open(struct inode *inode, struct file *file)
{
	return single_open(file, tsulab_show, NULL);
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops tsulab_proc_ops = {
	.proc_open	= tsulab_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};
#else
static const struct file_operations tsulab_proc_ops = {
	.open		= tsulab_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};
#endif

static int __init tsulab_init(void)
{
	struct lab_work *item, *tmp;
	unsigned int i;
	int ret;

	pr_info("Welcome to the Tomsk State University\n");

	if (nworks == 0 || nworks > 64 || max_active == 0 || max_active > 16)
		return -EINVAL;
	if (stage_ms < 1000)
		stage_ms = 1000;

	lab_wq = alloc_workqueue(TSULAB_WQ_NAME, WQ_UNBOUND, max_active);
	if (!lab_wq)
		return -ENOMEM;

	for (i = 0; i < nworks; i++) {
		item = kzalloc(sizeof(*item), GFP_KERNEL);
		if (!item) {
			ret = -ENOMEM;
			goto err_cancel;
		}

		item->id       = i + 1;
		item->stages   = MIN_STAGES + get_random_u32() % (MAX_STAGES - MIN_STAGES + 1);
		item->stage_ms = stage_ms + get_random_u32() % 1000;
		item->completed = 0;
		item->state    = LAB_QUEUED;
		INIT_WORK(&item->work, lab_work_handler);

		mutex_lock(&lab_lock);
		list_add_tail(&item->list, &lab_works);
		mutex_unlock(&lab_lock);

		pr_info("tsulab: work %u prepared: %u stages x %u ms\n",
			item->id, item->stages, item->stage_ms);

		if (!queue_work(lab_wq, &item->work))
			pr_warn("tsulab: work %u was already queued\n", item->id);
	}

	proc_entry = proc_create(PROC_NAME, 0444, NULL, &tsulab_proc_ops);
	if (!proc_entry) {
		ret = -ENOMEM;
		goto err_cancel;
	}

	pr_info("tsulab: %u works queued to '%s' (max_active=%u), init returns now\n",
		nworks, TSULAB_WQ_NAME, max_active);
	return 0;

err_cancel:
	atomic_set(&stopping, 1);
	list_for_each_entry_safe(item, tmp, &lab_works, list) {
		cancel_work_sync(&item->work);
		list_del(&item->list);
		kfree(item);
	}
	destroy_workqueue(lab_wq);
	return ret;
}

static void __exit tsulab_exit(void)
{
	struct lab_work *item, *tmp;
	unsigned int n_done = 0, n_stopped = 0, n_dropped = 0;

	proc_remove(proc_entry);

	atomic_set(&stopping, 1);

	list_for_each_entry(item, &lab_works, list) {
		bool was_pending = cancel_work_sync(&item->work);

		mutex_lock(&lab_lock);
		if (was_pending && item->state == LAB_QUEUED) {
			item->state = LAB_CANCELLED;
			n_dropped++;
			pr_info("tsulab: work %u CANCELLED before start (0/%u stages)\n",
				item->id, item->stages);
		} else if (item->state == LAB_DONE) {
			n_done++;
			pr_info("tsulab: work %u COMPLETED (%u/%u stages)\n",
				item->id, item->completed, item->stages);
		} else {
			item->state = LAB_CANCELLED;
			n_stopped++;
			pr_info("tsulab: work %u CANCELLED while running (%u/%u stages)\n",
				item->id, item->completed, item->stages);
		}
		mutex_unlock(&lab_lock);
	}

	destroy_workqueue(lab_wq);

	list_for_each_entry_safe(item, tmp, &lab_works, list) {
		list_del(&item->list);
		kfree(item);
	}

	pr_info("tsulab: all works accounted for: %u completed, %u cancelled while running, %u cancelled before start\n",
		n_done, n_stopped, n_dropped);
	pr_info("Tomsk State University forever!\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("TSU IPMKN student");
MODULE_DESCRIPTION("OS lab 4: long-running works in a dedicated workqueue");
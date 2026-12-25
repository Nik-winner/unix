#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/sizes.h>
#include <linux/blkdev.h>
#include <linux/blk-mq.h>
#include <linux/bvec.h>
#include <linux/highmem.h>
#include <linux/version.h>

#define DRV_NAME	"zeroblk"
#define ZERO_SECTOR	512U
#define ZERO_QDEPTH	64

static unsigned size_mb = 64;
module_param(size_mb, uint, 0444);
MODULE_PARM_DESC(size_mb, "Размер устройства в МиБ (по умолчанию 64)");

static unsigned long long read_requests;
module_param(read_requests, ullong, 0444);
MODULE_PARM_DESC(read_requests, "Обслужено запросов чтения");

static unsigned long long read_bytes;
module_param(read_bytes, ullong, 0444);
MODULE_PARM_DESC(read_bytes, "Выдано нулевых байт");

static int zeroblk_major;
static struct blk_mq_tag_set tag_set;
static struct gendisk *zdisk;

static blk_status_t zeroblk_queue_rq(struct blk_mq_hw_ctx *hctx,
				     const struct blk_mq_queue_data *bd)
{
	struct request *rq = bd->rq;
	struct req_iterator iter;
	struct bio_vec bvec;

	blk_mq_start_request(rq);

	if (req_op(rq) != REQ_OP_READ) {
		blk_mq_end_request(rq, BLK_STS_IOERR);
		return BLK_STS_OK;
	}

	rq_for_each_segment(bvec, rq, iter) {
		void *kaddr = bvec_kmap_local(&bvec);

		memset(kaddr, 0, bvec.bv_len);
		kunmap_local(kaddr);
	}

	read_requests++;
	read_bytes += blk_rq_bytes(rq);

	blk_mq_end_request(rq, BLK_STS_OK);
	return BLK_STS_OK;
}

static const struct blk_mq_ops zeroblk_mq_ops = {
	.queue_rq = zeroblk_queue_rq,
};

static const struct block_device_operations zeroblk_fops = {
	.owner = THIS_MODULE,
};

static void zeroblk_free_disk(struct gendisk *d)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
	blk_mq_destroy_queue(d->queue);
	blk_put_queue(d->queue);
	put_disk(d);
#else
	blk_cleanup_disk(d);
#endif
}

static int __init zeroblk_init(void)
{
	sector_t sectors;
	int ret;

	if (size_mb == 0)
		return -EINVAL;

	zeroblk_major = register_blkdev(0, DRV_NAME); /* 0 => динамический major */
	if (zeroblk_major < 0) {
		pr_err(DRV_NAME ": register_blkdev failed (%d)\n", zeroblk_major);
		return zeroblk_major;
	}

	memset(&tag_set, 0, sizeof(tag_set));
	tag_set.ops		= &zeroblk_mq_ops;
	tag_set.nr_hw_queues	= 1;
	tag_set.queue_depth	= ZERO_QDEPTH;
	tag_set.numa_node	= NUMA_NO_NODE;
	tag_set.flags		= 0;

	ret = blk_mq_alloc_tag_set(&tag_set);
	if (ret) {
		pr_err(DRV_NAME ": blk_mq_alloc_tag_set failed (%d)\n", ret);
		goto err_unreg;
	}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 9, 0)
	{
		struct queue_limits lim = {
			.logical_block_size	= ZERO_SECTOR,
			.physical_block_size	= ZERO_SECTOR,
		};
		zdisk = blk_mq_alloc_disk(&tag_set, &lim, NULL);
	}
#else
	zdisk = blk_mq_alloc_disk(&tag_set, NULL);
#endif
	if (IS_ERR(zdisk)) {
		ret = PTR_ERR(zdisk);
		goto err_tagset;
	}

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 9, 0)
	blk_queue_logical_block_size(zdisk->queue, ZERO_SECTOR);
	blk_queue_physical_block_size(zdisk->queue, ZERO_SECTOR);
	blk_queue_flag_set(QUEUE_FLAG_NONROT, zdisk->queue);
#endif

	zdisk->major	   = zeroblk_major;
	zdisk->first_minor = 0;
	zdisk->minors	   = 1;
	zdisk->fops	   = &zeroblk_fops;
	strscpy(zdisk->disk_name, DRV_NAME, DISK_NAME_LEN);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 17, 0)
	zdisk->flags |= GENHD_FL_NO_PART;	/* не искать таблицу разделов */
#else
	zdisk->flags |= GENHD_FL_NO_PART_SCAN;
#endif

	sectors = (sector_t)size_mb * SZ_1M / ZERO_SECTOR;
	set_capacity(zdisk, sectors);

	ret = add_disk(zdisk);
	if (ret) {
		pr_err(DRV_NAME ": add_disk failed (%d)\n", ret);
		goto err_disk;
	}

	pr_info(DRV_NAME ": /dev/%s major=%d size=%u MiB (%llu sectors), read-only zero source\n",
		DRV_NAME, zeroblk_major, size_mb, (unsigned long long)sectors);
	return 0;

err_disk:
	zeroblk_free_disk(zdisk);
err_tagset:
	blk_mq_free_tag_set(&tag_set);
err_unreg:
	unregister_blkdev(zeroblk_major, DRV_NAME);
	return ret;
}

static void __exit zeroblk_exit(void)
{
	del_gendisk(zdisk);
	zeroblk_free_disk(zdisk);
	blk_mq_free_tag_set(&tag_set);
	unregister_blkdev(zeroblk_major, DRV_NAME);
	pr_info(DRV_NAME ": unloaded, served %llu reads / %llu bytes\n",
		read_requests, read_bytes);
}

module_init(zeroblk_init);
module_exit(zeroblk_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Имитатор /dev/zero");
#include <linux/build-salt.h>
#include <linux/module.h>
#include <linux/vermagic.h>
#include <linux/compiler.h>

BUILD_SALT;

MODULE_INFO(vermagic, VERMAGIC_STRING);
MODULE_INFO(name, KBUILD_MODNAME);

__visible struct module __this_module
__attribute__((section(".gnu.linkonce.this_module"))) = {
	.name = KBUILD_MODNAME,
	.init = init_module,
#ifdef CONFIG_MODULE_UNLOAD
	.exit = cleanup_module,
#endif
	.arch = MODULE_ARCH_INIT,
};

MODULE_INFO(intree, "Y");

#ifdef CONFIG_RETPOLINE
MODULE_INFO(retpoline, "Y");
#endif

static const struct modversion_info ____versions[]
__used
__attribute__((section("__versions"))) = {
	{ 0xe3ae0b4d, "module_layout" },
	{ 0x6265c919, "sdio_writeb" },
	{ 0xf0695b75, "sdio_readb" },
	{ 0xd9846d93, "kmalloc_caches" },
	{ 0xd2b09ce5, "__kmalloc" },
	{ 0xd6ee688f, "vmalloc" },
	{ 0x2af59d26, "param_ops_int" },
	{ 0x98cf60b3, "strlen" },
	{ 0x1b17e06c, "kstrtoll" },
	{ 0x390477e6, "sdio_writesb" },
	{ 0xac364ac3, "sdio_enable_func" },
	{ 0x72233f13, "sdio_claim_irq" },
	{ 0x25170ad2, "down_interruptible" },
	{ 0xad27f361, "__warn_printk" },
	{ 0x7e58f148, "filp_close" },
	{ 0x917490b, "wait_for_completion_killable_timeout" },
	{ 0x5cd4fd31, "__dev_kfree_skb_any" },
	{ 0x3096be16, "names_cachep" },
	{ 0xc6f46339, "init_timer_key" },
	{ 0xa6093a32, "mutex_unlock" },
	{ 0x999e8297, "vfree" },
	{ 0x91715312, "sprintf" },
	{ 0x1fc9dc2c, "sysfs_remove_group" },
	{ 0xdda39e5a, "kthread_create_on_node" },
	{ 0x6f8c9a67, "__platform_driver_register" },
	{ 0x526c3a6c, "jiffies" },
	{ 0x67028526, "sdio_get_host_pm_caps" },
	{ 0xc66f9ad7, "skb_unlink" },
	{ 0x919d2a46, "param_ops_string" },
	{ 0xfd94814e, "complete_all" },
	{ 0xc6ed130f, "__netdev_alloc_skb" },
	{ 0xd9a5ea54, "__init_waitqueue_head" },
	{ 0x94e9a791, "skb_dequeue_tail" },
	{ 0x2097754f, "kernel_read" },
	{ 0x97934ecf, "del_timer_sync" },
	{ 0x60ea2d6, "kstrtoull" },
	{ 0xfb578fc5, "memset" },
	{ 0x9a76f11f, "__mutex_init" },
	{ 0x7c32d0f0, "printk" },
	{ 0x49e2c35b, "kthread_stop" },
	{ 0x3c3fce39, "__local_bh_enable_ip" },
	{ 0xa9cd7b5d, "sysfs_create_group" },
	{ 0x1c3e02e4, "memcmp" },
	{ 0x88a2d1b2, "platform_device_del" },
	{ 0x7c188cbb, "platform_device_alloc" },
	{ 0x262e823a, "wait_for_completion_interruptible" },
	{ 0xa1c76e0a, "_cond_resched" },
	{ 0x675bfdc, "platform_device_add" },
	{ 0xe5a21497, "kmem_cache_free" },
	{ 0x41aed6e7, "mutex_lock" },
	{ 0x6626afca, "down" },
	{ 0xc38c83b8, "mod_timer" },
	{ 0xd441ebc1, "skb_pull" },
	{ 0xfe487975, "init_wait_entry" },
	{ 0x1421e800, "sdio_readsb" },
	{ 0x75c73c67, "sdio_unregister_driver" },
	{ 0xb28cda68, "sdio_f0_writeb" },
	{ 0x3ceae226, "sdio_set_host_pm_flags" },
	{ 0x57a0c51d, "kmem_cache_alloc" },
	{ 0x9c1e5bf5, "queued_spin_lock_slowpath" },
	{ 0x174c4ee3, "sdio_release_irq" },
	{ 0x8ddd8aad, "schedule_timeout" },
	{ 0xbb313e3e, "wake_up_process" },
	{ 0xbc877a13, "kmem_cache_alloc_trace" },
	{ 0x3eeb2322, "__wake_up" },
	{ 0xb3f7646e, "kthread_should_stop" },
	{ 0x8c26d495, "prepare_to_wait_event" },
	{ 0x37a0cba, "kfree" },
	{ 0x4fcf188b, "memcpy" },
	{ 0xcf2a6966, "up" },
	{ 0x92540fbf, "finish_wait" },
	{ 0x29361773, "complete" },
	{ 0x28318305, "snprintf" },
	{ 0x7712f56e, "sdio_register_driver" },
	{ 0xd4dfedb5, "consume_skb" },
	{ 0xe8203bd4, "sdio_claim_host" },
	{ 0x4014357a, "platform_driver_unregister" },
	{ 0x7f02188f, "__msecs_to_jiffies" },
	{ 0x6e5606ed, "skb_put" },
	{ 0x3379d764, "down_timeout" },
	{ 0xb450a76f, "sdio_set_block_size" },
	{ 0x9e7d6bd0, "__udelay" },
	{ 0xcc89efc6, "sdio_disable_func" },
	{ 0xaee1afe2, "sdio_release_host" },
	{ 0x3966c6d0, "filp_open" },
};

static const char __module_depends[]
__used
__attribute__((section(".modinfo"))) =
"depends=";

MODULE_ALIAS("sdio:c07v*d*");

MODULE_INFO(srcversion, "79197CC8EE356F2B6FBB404");

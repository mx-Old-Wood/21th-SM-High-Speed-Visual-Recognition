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
	{ 0x4cabed9, "rfkill_register" },
	{ 0x6f8c9a67, "__platform_driver_register" },
	{ 0x7ce05a0a, "aicbsp_set_subsys" },
	{ 0x3716ff38, "rfkill_alloc" },
	{ 0x7c32d0f0, "printk" },
	{ 0x88a2d1b2, "platform_device_del" },
	{ 0x7c188cbb, "platform_device_alloc" },
	{ 0x675bfdc, "platform_device_add" },
	{ 0xaad6d92f, "rfkill_init_sw_state" },
	{ 0xdb68bbad, "rfkill_destroy" },
	{ 0x4014357a, "platform_driver_unregister" },
	{ 0x83eb21c, "rfkill_unregister" },
};

static const char __module_depends[]
__used
__attribute__((section(".modinfo"))) =
"depends=aic8800_bsp";


MODULE_INFO(srcversion, "003F70D94B680D14AF460D4");

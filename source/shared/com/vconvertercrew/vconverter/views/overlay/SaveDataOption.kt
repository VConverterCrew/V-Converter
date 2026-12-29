package com.vconvertercrew.vconverter.views.overlay

fun saveDataOption(clear: () -> Unit): MenuOption = MenuOption.Confirm(
    "Clear Save Data",
    "Puts every V-Converter option back to its default.",
    listOf("This will reset", "all your options.", "Are you sure?"),
    "Delete",
    clear
)
